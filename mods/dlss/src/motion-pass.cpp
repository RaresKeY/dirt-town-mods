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
    float reproj_row0[4];
    float reproj_row1[4];
    float reproj_row3[4];
    float sky_row0[4];
    float sky_row1[4];
    float sky_row3[4];
    uint32_t width, height;
    float jitter_clip[2];
    float inv_render_size[2];
    float half_render_size[2];
    uint32_t reset;
    float clear_depth;
    uint32_t stationary, padding;
};
static_assert(offsetof(CameraConstants, width) == 96);
static_assert(offsetof(CameraConstants, reset) == 128);
static_assert(sizeof(CameraConstants) == 144);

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
constexpr uint32_t rg16_float = 28; // SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT in SDL 3.4.16
constexpr uint32_t storage_write_and_sample = 0x21;
constexpr uint32_t group_side = 8;

bool axis_within_45_deg(const float* current_vp, const float* previous_vp, int row) {
    float dot = 0.0f, current_squared = 0.0f, previous_squared = 0.0f;
    for (int col = 0; col < 3; ++col) {
        const float current = current_vp[4 * col + row];
        const float previous = previous_vp[4 * col + row];
        dot += current * previous;
        current_squared += current * current;
        previous_squared += previous * previous;
    }
    return dot >= 0.0f && 2.0f * dot * dot >= current_squared * previous_squared;
}

bool camera_cut(const CameraHistory& frame, const float* delta) {
    float translation_squared = 0.0f;
    for (int axis = 0; axis < 3; ++axis)
        translation_squared += delta[axis] * delta[axis];
    // One-frame cuts over eight metres or 45 degrees (pitch, yaw, or roll) need a fresh temporal image.
    return !(translation_squared <= 64.0f
             && axis_within_45_deg(frame.current_vp, frame.previous_vp, 3)
             && axis_within_45_deg(frame.current_vp, frame.previous_vp, 0)
             && axis_within_45_deg(frame.current_vp, frame.previous_vp, 1));
}

void precompute_camera_matrices(CameraConstants& camera, const CameraHistory& frame, const float* delta) {
    auto mat = [](const float* m, int r, int c) -> double {
        return static_cast<double>(m[4 * c + r]);
    };
    const double dx = static_cast<double>(delta[0]);
    const double dy = static_cast<double>(delta[1]);
    const double dz = static_cast<double>(delta[2]);

    // M_reproj = P_prev * T(cameraDelta) * P_jit^-1 (only rows 0, 1, 3 are used).
    constexpr int rows[3] = {0, 1, 3};
    float* dst_reproj[3] = {camera.reproj_row0, camera.reproj_row1, camera.reproj_row3};
    for (int ri = 0; ri < 3; ++ri) {
        const int r = rows[ri];
        const double a0 = mat(frame.previous_vp, r, 0);
        const double a1 = mat(frame.previous_vp, r, 1);
        const double a2 = mat(frame.previous_vp, r, 2);
        const double a3 = a0 * dx + a1 * dy + a2 * dz + mat(frame.previous_vp, r, 3);
        for (int c = 0; c < 4; ++c) {
            const double v = a0 * mat(frame.inverse_raster_vp, 0, c)
                           + a1 * mat(frame.inverse_raster_vp, 1, c)
                           + a2 * mat(frame.inverse_raster_vp, 2, c)
                           + a3 * mat(frame.inverse_raster_vp, 3, c);
            dst_reproj[ri][c] = static_cast<float>(v);
        }
    }

    // M_sky maps float3(clipXY, 1.0) -> prev_sky_clip.xyw when p0.w/p1.w are independent of clipXY.
    const double q30 = mat(frame.inverse_raster_vp, 3, 0);
    const double q31 = mat(frame.inverse_raster_vp, 3, 1);
    const double q32 = mat(frame.inverse_raster_vp, 3, 2);
    const double q33 = mat(frame.inverse_raster_vp, 3, 3);
    const double w0 = 0.5 * q32 + q33;
    const double w1 = 0.25 * q32 + q33;
    if (__builtin_fabs(q30) <= 1e-7 && __builtin_fabs(q31) <= 1e-7
        && __builtin_fabs(w0) > 1e-7 && __builtin_fabs(w1) > 1e-7) {
        const double inv_w0 = 1.0 / w0;
        const double inv_w1 = 1.0 / w1;
        const double alpha = inv_w1 - inv_w0;
        const double beta = 0.25 * inv_w1 - 0.5 * inv_w0;
        double d[3][3];
        for (int k = 0; k < 3; ++k) {
            d[k][0] = alpha * mat(frame.inverse_raster_vp, k, 0);
            d[k][1] = alpha * mat(frame.inverse_raster_vp, k, 1);
            d[k][2] = beta * mat(frame.inverse_raster_vp, k, 2) + alpha * mat(frame.inverse_raster_vp, k, 3);
        }
        const double current_w = mat(frame.current_vp, 3, 0) * d[0][2]
                               + mat(frame.current_vp, 3, 1) * d[1][2]
                               + mat(frame.current_vp, 3, 2) * d[2][2];
        if (__builtin_fabs(current_w) > 1e-6) {
            const double sign = current_w < 0.0 ? -1.0 : 1.0;
            float* dst_sky[3] = {camera.sky_row0, camera.sky_row1, camera.sky_row3};
            for (int ri = 0; ri < 3; ++ri) {
                const int r = rows[ri];
                const double p0 = mat(frame.previous_vp, r, 0);
                const double p1 = mat(frame.previous_vp, r, 1);
                const double p2 = mat(frame.previous_vp, r, 2);
                for (int c = 0; c < 3; ++c)
                    dst_sky[ri][c] = static_cast<float>(sign * (p0 * d[0][c] + p1 * d[1][c] + p2 * d[2][c]));
                dst_sky[ri][3] = 0.0f;
            }
        }
    }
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
    dt_mip_bias_leave_scene();
    if (!needs_temporal_motion(frame.width, frame.height)) {
#ifdef DT_TRACK_RIGID
        discard_pending_custom_draws();
#endif
        dt_fxaa_set_in_main_scene_post(false);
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
                const TextureInfo info{0, rg16_float, usage,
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
                    for (int i = 0; i < 16; ++i)
                        still &= frame.current_vp[i] == frame.previous_vp[i];
                    float delta[3];
                    for (int i = 0; i < 3; ++i) {
                        delta[i] = frame.current_origin[i] - frame.previous_origin[i];
                        still &= delta[i] == 0.0f;
                    }
                    const double width_d = static_cast<double>(frame.width);
                    const double height_d = static_cast<double>(frame.height);
                    camera.width = frame.width;
                    camera.height = frame.height;
                    camera.jitter_clip[0] = static_cast<float>(2.0 * static_cast<double>(frame.jitter[0]) / width_d);
                    camera.jitter_clip[1] = static_cast<float>(-2.0 * static_cast<double>(frame.jitter[1]) / height_d);
                    camera.inv_render_size[0] = static_cast<float>(1.0 / width_d);
                    camera.inv_render_size[1] = static_cast<float>(1.0 / height_d);
                    camera.half_render_size[0] = static_cast<float>(0.5 * width_d);
                    camera.half_render_size[1] = static_cast<float>(-0.5 * height_d);
                    camera.reset = new_surface || !frame.valid || frame.sequence != motion.last_sequence + 2
                                || camera_cut(frame, delta);
                    camera.clear_depth = 0.0f;
                    camera.stationary = still;
                    if (!camera.reset && !still)
                        precompute_camera_matrices(camera, frame, delta);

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
                    dt_probe_ngx(device, command, frame.scene, depth, motion.surface, frame.jitter);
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
#if defined(DT_PRESENT_TEMPORAL) && !defined(DT_READBACK)
    dt_fxaa_set_in_main_scene_post(true);
    dt_stock_post(renderer, command, view);
    dt_fxaa_set_in_main_scene_post(false);
#else
    dt_stock_post(renderer, command, view);
#endif
}
}
