#include "rigid-draws.h"

namespace {

struct ShaderInfo {
    size_t size;
    const unsigned char* code;
    const char* entry;
    uint32_t format, stage, samplers, storage_textures, storage_buffers, uniforms, properties;
};
struct VertexBufferLayout { uint32_t slot, stride, input_rate, step_rate; };
struct VertexAttribute { uint32_t location, slot, format, offset; };
struct VertexInput {
    const VertexBufferLayout* buffers;
    uint32_t buffer_count;
    const VertexAttribute* attributes;
    uint32_t attribute_count;
};
struct Rasterizer {
    uint32_t fill, cull, front_face;
    float bias, bias_clamp, bias_slope;
    bool enable_bias, enable_clip;
};
struct Multisample { uint32_t samples, mask; bool enable_mask, alpha_to_coverage; };
struct Stencil { uint32_t fail, depth_fail, pass, compare; };
struct DepthState {
    uint32_t compare;
    Stencil back, front;
    uint8_t compare_mask, write_mask;
    bool test, write, stencil_test;
    uint8_t padding[3];
};
struct ColorBlend {
    uint32_t src_rgb, dst_rgb, rgb, src_alpha, dst_alpha, alpha;
    uint8_t write_mask;
    bool blend, use_mask;
    uint8_t padding;
};
struct ColorFormat { uint32_t format; ColorBlend blend; };
struct PipelineTargets {
    const ColorFormat* colors;
    uint32_t count, depth_format;
    bool has_depth;
};
struct GraphicsPipelineInfo {
    void* vertex_shader;
    void* pixel_shader;
    VertexInput input;
    uint32_t topology;
    Rasterizer raster;
    Multisample multisample;
    DepthState depth;
    PipelineTargets targets;
    uint32_t properties;
};
struct ColorTarget {
    void* texture;
    uint32_t mip, layer;
    float clear[4];
    uint32_t load, store;
    void* resolve;
    uint32_t resolve_mip, resolve_layer;
    bool cycle, resolve_cycle;
};
struct DrawConstants {
    RigidTransform current, previous;
    float width, height, jitter_x, jitter_y;
};
static_assert(sizeof(ShaderInfo) == 56 && sizeof(ColorTarget) == 64 && sizeof(DrawConstants) == 272);
static_assert(offsetof(GraphicsPipelineInfo, topology) == 48 && offsetof(GraphicsPipelineInfo, targets) == 136
              && sizeof(GraphicsPipelineInfo) == 168);

constexpr uint32_t dxil = 8, rg32_float = 31, d32_float = 60;
constexpr uint32_t float3_attribute = 11, equal = 3;

} // namespace

extern "C" {
extern __attribute__((visibility("hidden"))) const unsigned char dt_rigid_vertex[], dt_rigid_pixel[];
extern __attribute__((visibility("hidden"))) const uint32_t dt_rigid_vertex_length, dt_rigid_pixel_length;
GAME_ABI void* dt_create_gpu_shader(void*, const ShaderInfo*);
GAME_ABI void* dt_create_graphics_pipeline(void*, const GraphicsPipelineInfo*);
GAME_ABI void dt_release_gpu_shader(void*, void*);
GAME_ABI void dt_end_render(void*);
}

void* create_rigid_pipeline(void* device) {
    const ShaderInfo vertex_info{dt_rigid_vertex_length, dt_rigid_vertex, "vertex_main", dxil, 0, 0, 0, 0, 1, 0};
    const ShaderInfo pixel_info{dt_rigid_pixel_length, dt_rigid_pixel, "pixel_main", dxil, 1, 0, 0, 0, 0, 0};
    void* vertex = dt_create_gpu_shader(device, &vertex_info);
    void* pixel = vertex ? dt_create_gpu_shader(device, &pixel_info) : nullptr;
    void* pipeline = nullptr;
    if (pixel) {
        // The stock opaque mesh pipeline binds a 28-byte record at vertex slot zero.
        const VertexBufferLayout vertex_layout{0, 28, 0, 0};
        const VertexAttribute attributes[]{{0, 0, float3_attribute, 0}, {1, 0, float3_attribute, 12}};
        const ColorFormat target{rg32_float, {}};
        auto info = GraphicsPipelineInfo{};
        info.vertex_shader = vertex;
        info.pixel_shader = pixel;
        info.input = {&vertex_layout, 1, attributes, 2};
        info.depth.compare = equal;
        info.depth.test = true;
        info.targets = {&target, 1, d32_float, true};
        pipeline = dt_create_graphics_pipeline(device, &info);
        dt_release_gpu_shader(device, pixel);
    }
    if (vertex)
        dt_release_gpu_shader(device, vertex);
    return pipeline;
}

#ifdef DT_REPLAY_SKIN
extern "C" {
extern __attribute__((visibility("hidden"))) const unsigned char dt_skin_vertex[];
extern __attribute__((visibility("hidden"))) const uint32_t dt_skin_vertex_length;
}

void* create_skin_pipeline(void* device) {
    const ShaderInfo vertex_info{dt_skin_vertex_length, dt_skin_vertex, "skin_vertex_main", dxil, 0, 0, 0, 0, 3, 0};
    const ShaderInfo pixel_info{dt_rigid_pixel_length, dt_rigid_pixel, "pixel_main", dxil, 1, 0, 0, 0, 0, 0};
    void* vertex = dt_create_gpu_shader(device, &vertex_info);
    void* pixel = vertex ? dt_create_gpu_shader(device, &pixel_info) : nullptr;
    void* pipeline = nullptr;
    if (pixel) {
        const VertexBufferLayout vertex_layout{0, 44, 0, 0};
        constexpr uint32_t ubyte4 = 16, unorm_ubyte4 = 20;
        const VertexAttribute attrs[]{{0, 0, float3_attribute, 0}, {3, 0, ubyte4, 28}, {4, 0, unorm_ubyte4, 32}};
        const ColorFormat target{rg32_float, {}};
        auto info = GraphicsPipelineInfo{};
        info.vertex_shader = vertex;
        info.pixel_shader = pixel;
        info.input = {&vertex_layout, 1, attrs, 3};
        info.depth.compare = equal;
        info.depth.test = true;
        info.targets = {&target, 1, d32_float, true};
        pipeline = dt_create_graphics_pipeline(device, &info);
        dt_release_gpu_shader(device, pixel);
    }
    if (vertex)
        dt_release_gpu_shader(device, vertex);
    return pipeline;
}
#endif

void* begin_rigid_replay(void* command, void* pipeline, void* motion, void* depth) {
    if (static_cast<const TextureInfo*>(depth)->format != d32_float)
        return nullptr;
    // The loaded scene depth rejects hidden replay fragments. Depth writes
    // are disabled, so the upscaler and other stock passes see the same depth.
    const ColorTarget target{motion, 0, 0, {}, 0, 0, nullptr, 0, 0, false, false};
    const DepthTarget z_buffer{depth, 0.0f, 0, 0, 2, 1, false, 0, 0, 0};
    void* pass = dt_stock_begin_render(command, &target, 1, &z_buffer);
    if (pass)
        dt_stock_bind_graphics(pass, pipeline);
    return pass;
}

void replay_rigid_draw(void* command, void* pass, const RigidDraw& current, const RigidDraw& previous,
                        uint32_t width, uint32_t height, const float* current_jitter, const float* previous_jitter) {
    const auto& key = current.key;
    const BufferBinding vertex{key.vertex_buffer, key.vertex_offset};
    const DrawConstants constants{current.transform, previous.transform, float(width), float(height),
                                   current_jitter[0] - previous_jitter[0], current_jitter[1] - previous_jitter[1]};
    dt_stock_bind_vertex(pass, 0, &vertex, 1);
    dt_stock_vertex_uniform(command, 0, &constants, sizeof(constants));
    if (key.index_buffer) {
        const BufferBinding index{key.index_buffer, key.index_offset};
        dt_stock_bind_index(pass, &index, key.index_size);
        dt_stock_draw_indexed(pass, key.count, 1, key.first, key.base_vertex, 0);
    } else {
        dt_stock_draw_primitives(pass, key.count, 1, key.first, 0);
    }
}

void end_rigid_replay(void* pass) {
    dt_end_render(pass);
}
