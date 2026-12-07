// Native D3D12 motion pass using the game's own SDL GPU command buffer.
#include "renderer-state.h"
#ifdef DT_TRACK_RIGID
#include "rigid-draws.h"
#endif
#if defined(DT_PRESENT_TEMPORAL) && !defined(DT_READBACK)
#include "temporal-present.h"
#endif

namespace {

struct CameraConstants {
    float inverse_raster_vp[16];
    float previous_vp[16];
    uint32_t width, height;
    float jitter[2];
    uint32_t reset;
    float clear_depth;
    uint32_t stationary, padding;
    float camera_delta[3];
    float padding2;
    float current_vp[16];
};
static_assert(offsetof(CameraConstants, current_vp) == 176);
static_assert(sizeof(CameraConstants) == 240);

struct PipelineInfo {
    size_t code_size;
    const unsigned char* code;
    const char* entry;
    uint32_t format, samplers, read_textures, read_buffers, write_textures, write_buffers;
    uint32_t uniforms, threads_x, threads_y, threads_z, properties;
};
struct StorageTexture {
    void* texture;
    uint32_t mip{}, layer{}, cycle{};
};
struct SamplerBinding {
    void* texture;
    void* sampler;
};
static_assert(sizeof(PipelineInfo) == 72 && sizeof(StorageTexture) == 24);

constexpr uint32_t dxil_format = 8;
constexpr uint32_t rg32_float = 31; // SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT in SDL 3.4.16
constexpr uint32_t storage_write_and_sample = 0x21;
constexpr uint32_t group_side = 8;

bool camera_cut(const CameraHistory& frame, const float* delta) {
    float translation_squared = 0.0f;
    float facing = 0.0f, current_squared = 0.0f, previous_squared = 0.0f;
    for (int axis = 0; axis < 3; ++axis) {
        translation_squared += delta[axis] * delta[axis];
        const float current = frame.current_vp[4 * axis + 3];
        const float previous = frame.previous_vp[4 * axis + 3];
        facing += current * previous;
        current_squared += current * current;
        previous_squared += previous * previous;
    }
    // One-frame cuts over eight metres or 45 degrees need a fresh temporal image.
    return !(translation_squared <= 64.0f && facing >= 0.0f
             && 2.0f * facing * facing >= current_squared * previous_squared);
}

} // namespace

extern "C" {
extern DT_HIDDEN const unsigned char dt_motion_dxil[];
extern DT_HIDDEN const uint32_t dt_motion_dxil_length;

GAME_ABI void* dt_create_compute_pipeline(void*, const PipelineInfo*);
GAME_ABI void* dt_begin_compute(void*, const StorageTexture*, uint32_t, const void*, uint32_t);
GAME_ABI void dt_bind_compute(void*, void*);
GAME_ABI void dt_bind_compute_samplers(void*, uint32_t, const SamplerBinding*, uint32_t);
GAME_ABI void dt_push_compute_constants(void*, uint32_t, const void*, uint32_t);
GAME_ABI void dt_dispatch_compute(void*, uint32_t, uint32_t, uint32_t);
GAME_ABI void dt_end_compute(void*);
GAME_ABI void dt_stock_post(void*, void*, void*);
#ifdef DT_READBACK
GAME_ABI void dt_check_motion(void* device, void* command, void* surface,
                              uint32_t width, uint32_t height, uint32_t kind, uint64_t frame);
#endif
#if defined(DT_PROBE_NGX) && !defined(DT_PRESENT_TEMPORAL)
GAME_ABI void dt_probe_ngx(void*, void*, void*, void*, void*, const float*);
#endif

extern "C" uint32_t dt_off_renderer_tail;

GAME_ABI void dt_emit_motion(void* renderer, void* command, void* view) {
    const auto* render = static_cast<const unsigned char*>(renderer);
    auto& motion = dt_motion_state;
    const auto& frame = dt_view_history;
    const size_t rd = dt_off_renderer_tail;
    const auto* owner = *reinterpret_cast<const unsigned char* const*>(render + 0xb28 + rd);
    void* depth = *reinterpret_cast<void* const*>(render + 0xb30 + rd);
    void* sampler = *reinterpret_cast<void* const*>(render + 0xb88 + rd);
    motion.last_command = nullptr;

#if defined(DT_PRESENT_TEMPORAL) && !defined(DT_READBACK)
    if (!needs_temporal_motion(frame.width, frame.height)) {
        dt_stock_post(renderer, command, view);
        return;
    }
#endif

    // The main post chain remains the consumer of the player's normal render targets.
    // Its call must run even when the temporal input path cannot submit.
    motion.stage = 1;
    if (owner && command && depth && sampler && frame.width && frame.height
        && *reinterpret_cast<const uint32_t*>(owner + 0x30) == dxil_format) {
        void* device = *reinterpret_cast<void* const*>(owner);
        const bool same_device = device == motion.device;
        if (!same_device) {
            // A new SDL GPU device owns its own resource set. The destroyed device
            // releases its own resources, so the old handles must not be used here.
            motion.device = device;
            motion.surface = nullptr;
            const PipelineInfo info{dt_motion_dxil_length, dt_motion_dxil, "main", dxil_format,
                                    1, 0, 0, 1, 0, 1, group_side, group_side, 1, 0};
            motion.pipeline = dt_create_compute_pipeline(device, &info);
        }
        motion.stage = 2;
        if (motion.pipeline) {
            bool new_surface = false;
            if (!motion.surface || motion.width != frame.width || motion.height != frame.height) {
                uint32_t usage = storage_write_and_sample;
#ifdef DT_REPLAY_RIGID
                usage |= 2;  // Color target for depth-tested mesh motion.
#endif
                const TextureInfo info{0, rg32_float, usage,
                                       frame.width, frame.height, 1, 1, 0, 0};
                if (void* replacement = dt_create_texture(device, &info)) {
                    if (motion.surface)
                        dt_release_texture(device, motion.surface);
                    motion.surface = replacement;
                    motion.width = frame.width;
                    motion.height = frame.height;
                    ++motion.allocations;
                    new_surface = true;
                }
            }
            motion.stage = 3;
            if (motion.surface && motion.width == frame.width && motion.height == frame.height) {
                const StorageTexture output{motion.surface};
                if (void* pass = dt_begin_compute(command, &output, 1, nullptr, 0)) {
                    CameraConstants camera{};
                    bool still = true;
                    for (int i = 0; i < 16; ++i) {
                        camera.inverse_raster_vp[i] = frame.inverse_raster_vp[i];
                        camera.current_vp[i] = frame.current_vp[i];
                        camera.previous_vp[i] = frame.previous_vp[i];
                        still &= camera.current_vp[i] == camera.previous_vp[i];
                    }
                    for (int i = 0; i < 3; ++i) {
                        camera.camera_delta[i] = frame.current_origin[i] - frame.previous_origin[i];
                        still &= camera.camera_delta[i] == 0.0f;
                    }
                    camera.width = frame.width;
                    camera.height = frame.height;
                    camera.jitter[0] = frame.jitter[0];
                    camera.jitter[1] = frame.jitter[1];
                    camera.reset = new_surface || !frame.valid || frame.sequence != motion.last_sequence + 2
                                || camera_cut(frame, camera.camera_delta);
                    camera.clear_depth = 0.0f;
                    camera.stationary = still;

                    const SamplerBinding input{depth, sampler};
                    dt_bind_compute(pass, motion.pipeline);
                    dt_bind_compute_samplers(pass, 0, &input, 1);
                    dt_push_compute_constants(command, 0, &camera, sizeof(camera));
                    dt_dispatch_compute(pass, (frame.width + group_side - 1) / group_side,
                                        (frame.height + group_side - 1) / group_side, 1);
                    dt_end_compute(pass);
#ifdef DT_READBACK
                    dt_check_motion(device, command, motion.surface, frame.width, frame.height,
                                    camera.reset ? 2 : camera.stationary, frame.sequence);
#endif
#ifdef DT_TRACK_RIGID
                    finish_rigid_frame(command, motion.surface, depth, camera.reset);
#endif
#if defined(DT_PROBE_NGX) && !defined(DT_PRESENT_TEMPORAL)
                    dt_probe_ngx(device, command, frame.scene, depth, motion.surface, camera.jitter);
#endif
                    ++motion.submissions;
                    motion.resets += camera.reset;
                    motion.last_sequence = frame.sequence;
                    motion.last_command = command;
                    motion.last_renderer = renderer;
                    motion.stage = 4;
                    motion.reset = camera.reset;
                }
            }
        }
    }
    dt_stock_post(renderer, command, view);
}
}
