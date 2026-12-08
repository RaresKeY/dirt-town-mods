#include "chain_types.h"

#include <immintrin.h>

namespace dt_chain {
namespace {

using GetLocalBoundsFn = DT_MS_ABI void* (*)(JoltAABox* sret, const void* shape_this);
using CollectorAddHitFn = DT_MS_ABI void (*)(HitCollector* collector, const CollideShapeResult* hit);

inline float sqrt_f(float x) noexcept {
    return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
}

inline float fabs_f(float x) noexcept {
    return _mm_cvtss_f32(_mm_andnot_ps(_mm_set_ss(-0.0f), _mm_set_ss(x)));
}

inline int32_t floor_i32(float x) noexcept {
    return _mm_cvttss_si32(_mm_floor_ss(_mm_setzero_ps(), _mm_set_ss(x)));
}

inline float read_f32(const void* base, size_t off) noexcept {
    float v = 0.0f;
    copy_bytes(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

inline uint16_t read_u16(const uint8_t* p) noexcept {
    uint16_t v = 0;
    copy_bytes(&v, p, 2);
    return v;
}

inline void f3_sub(const float a[3], const float b[3], float out[3]) noexcept {
    out[0] = a[0] - b[0];
    out[1] = a[1] - b[1];
    out[2] = a[2] - b[2];
}

inline float f3_dot(const float a[3], const float b[3]) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

inline void f3_cross(const float a[3], const float b[3], float out[3]) noexcept {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

// Column-major 3x3 rotation matrix from Jolt Quat (x, y, z, w).
struct Mat3f {
    float c0[3];
    float c1[3];
    float c2[3];
};

inline void quat_to_mat3(const float q[4], Mat3f& m) noexcept {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    m.c0[0] = 1.0f - 2.0f * (yy + zz);
    m.c0[1] = 2.0f * (xy + wz);
    m.c0[2] = 2.0f * (xz - wy);

    m.c1[0] = 2.0f * (xy - wz);
    m.c1[1] = 1.0f - 2.0f * (xx + zz);
    m.c1[2] = 2.0f * (yz + wx);

    m.c2[0] = 2.0f * (xz + wy);
    m.c2[1] = 2.0f * (yz - wx);
    m.c2[2] = 1.0f - 2.0f * (xx + yy);
}

inline void mat3_mul_v(const Mat3f& m, const float v[3], float out[3]) noexcept {
    out[0] = m.c0[0] * v[0] + m.c1[0] * v[1] + m.c2[0] * v[2];
    out[1] = m.c0[1] * v[0] + m.c1[1] * v[1] + m.c2[1] * v[2];
    out[2] = m.c0[2] * v[0] + m.c1[2] * v[1] + m.c2[2] * v[2];
}

inline void mat3_mul_t_v(const Mat3f& m, const float v[3], float out[3]) noexcept {
    out[0] = f3_dot(m.c0, v);
    out[1] = f3_dot(m.c1, v);
    out[2] = f3_dot(m.c2, v);
}

// Precomputed HeightFieldShape indexing metadata (eliminates 3x hardware div per GetPosition).
struct HFContext {
    const JoltHeightFieldShape* hf;
    uint32_t sample_count;
    uint32_t block_size;
    uint32_t block_shift;
    bool pow2_block;
    uint32_t num_blocks;
    uint32_t level_offset;
    uint32_t grid_stride;
    uint32_t bits_per_sample;
    uint32_t sample_mask;
    float inv_sample_mask;
    uint32_t subshape_bits;
    uint32_t subshape_mask;
    uint32_t subshape_base_masked;
    uint32_t subshape_shift;
    bool valid;
};

inline void init_hf_context(const HeightFieldObstacle* obs, HFContext& ctx) noexcept {
    const JoltHeightFieldShape* hf = obs->hf;
    ctx.hf = hf;
    ctx.valid = false;
    if (hf == nullptr || hf->sample_count < 2u || hf->block_size == 0u ||
        hf->height_bytes == 0u || hf->sample_mask == 0u ||
        hf->range_blocks == nullptr || hf->height_samples == nullptr) {
        return;
    }

    const uint32_t sc = hf->sample_count;
    const uint32_t bs = hf->block_size;
    ctx.sample_count = sc;
    ctx.block_size = bs;
    ctx.pow2_block = ((bs & (bs - 1u)) == 0u);
    ctx.block_shift = ctx.pow2_block ? static_cast<uint32_t>(__builtin_ctz(bs)) : 0u;
    ctx.num_blocks = ctx.pow2_block ? (sc >> ctx.block_shift) : (sc / bs);
    if (ctx.num_blocks == 0u) {
        return;
    }

    const uint32_t level = (ctx.num_blocks <= 1u)
        ? 0u
        : (31u - static_cast<uint32_t>(__builtin_clz(ctx.num_blocks - 1u)));
    static constexpr uint32_t kRangeBlockOffsets[12] = {
        0u, 1u, 5u, 21u, 85u, 341u, 1365u, 5461u, 21845u, 87381u, 349525u, 1398101u
    };
    ctx.level_offset = (level < 12u) ? kRangeBlockOffsets[level] : 0u;
    ctx.grid_stride = (ctx.num_blocks + 1u) >> 1;
    ctx.bits_per_sample = hf->bits_per_sample;
    ctx.sample_mask = hf->sample_mask;
    ctx.inv_sample_mask = 1.0f / static_cast<float>(hf->sample_mask);

    const uint32_t idx_bits = 32u - static_cast<uint32_t>(__builtin_clz(sc - 1u));
    ctx.subshape_bits = 2u * idx_bits + 1u;
    ctx.subshape_shift = obs->subshape_bit_pos;
    const uint64_t raw_mask = (ctx.subshape_bits >= 32u)
        ? 0xffffffffULL
        : ((1ULL << ctx.subshape_bits) - 1ULL);
    ctx.subshape_mask = static_cast<uint32_t>(raw_mask << ctx.subshape_shift);
    ctx.subshape_base_masked = obs->subshape_id_val & ~ctx.subshape_mask;
    ctx.valid = true;
}

inline uint32_t encode_hf_subshape(const HFContext& ctx,
                                        uint32_t x,
                                        uint32_t z,
                                        uint32_t tri_idx) noexcept {
    const uint32_t local_id = (z * ctx.sample_count + x) * 2u + tri_idx;
    return ctx.subshape_base_masked | (local_id << ctx.subshape_shift);
}

inline uint16_t read_hf_sample(const HFContext& ctx, uint32_t x, uint32_t z) noexcept {
    const uint32_t bit_pos = (z * ctx.sample_count + x) * ctx.bits_per_sample;
    const uint8_t* p = ctx.hf->height_samples + (bit_pos >> 3);
    const uint32_t raw24 = static_cast<uint32_t>(read_u16(p)) |
                                (static_cast<uint32_t>(p[2]) << 16);
    return static_cast<uint16_t>((raw24 >> (bit_pos & 7u)) & ctx.sample_mask);
}

inline void read_hf_block_minmax(const HFContext& ctx,
                                 uint32_t bx,
                                 uint32_t bz,
                                 uint16_t& out_min,
                                 uint16_t& out_max) noexcept {
    const HFRangeBlock& rb = ctx.hf->range_blocks[
        ctx.level_offset + (bz >> 1) * ctx.grid_stride + (bx >> 1)];
    const uint32_t sub = (bx & 1u) | ((bz & 1u) << 1);
    out_min = rb.min_h[sub];
    out_max = rb.max_h[sub];
}

// Decode vertex Y position in HF-local coordinates; returns false if no-collision sentinel.
// Matches Jolt HeightFieldShape::GetPosition (0x1416cf440) bit-for-bit including +0.5f!
inline bool decode_hf_vertex_y(const HFContext& ctx,
                               uint32_t x,
                               uint32_t z,
                               float& out_y) noexcept {
    const uint16_t sample = read_hf_sample(ctx, x, z);
    if (sample == ctx.sample_mask) {
        return false;
    }
    const uint32_t bx = ctx.pow2_block ? (x >> ctx.block_shift) : (x / ctx.block_size);
    const uint32_t bz = ctx.pow2_block ? (z >> ctx.block_shift) : (z / ctx.block_size);
    uint16_t min_h = 0, max_h = 0;
    read_hf_block_minmax(ctx, bx, bz, min_h, max_h);
    const float scale_h = static_cast<float>(max_h - min_h) * ctx.inv_sample_mask;
    const float y_unscaled = static_cast<float>(min_h) + scale_h * (static_cast<float>(sample) + 0.5f);
    out_y = ctx.hf->offset[1] + ctx.hf->scale[1] * y_unscaled;
    return true;
}

inline uint8_t read_hf_cell_edge_bits(const HFContext& ctx, uint32_t x, uint32_t z) noexcept {
    const uint32_t bit_pos = 3u * (z * (ctx.sample_count - 1u) + x);
    const uint8_t* p = ctx.hf->active_edges + (bit_pos >> 3);
    const uint16_t raw = static_cast<uint16_t>(read_u16(p) >> (bit_pos & 7u));
    return static_cast<uint8_t>(raw & 7u);
}

inline uint8_t get_hf_active_edges(const HFContext& ctx,
                                        uint32_t x,
                                        uint32_t z,
                                        uint32_t tri_idx) noexcept {
    if (ctx.hf->active_edges == nullptr) {
        return 7u;
    }
    const uint8_t cell_bits = read_hf_cell_edge_bits(ctx, x, z);
    if (tri_idx == 0u) {
        return cell_bits;
    }
    const uint8_t diag = static_cast<uint8_t>((cell_bits >> 2) & 1u);
    const uint8_t right = (x == ctx.sample_count - 2u)
        ? 2u
        : static_cast<uint8_t>((read_hf_cell_edge_bits(ctx, x + 1u, z) & 1u) << 1);
    const uint8_t top = (z == 0u)
        ? 4u
        : static_cast<uint8_t>(((read_hf_cell_edge_bits(ctx, x, z - 1u) >> 1) & 1u) << 2);
    return static_cast<uint8_t>(diag | right | top);
}

// Compute exact HF-local padded AABB matching ComputeShapeAABBInHFLocal (0x141399cf0) + AABBToHFCellBounds (0x141399fb0).
struct HFLocalQueryBounds {
    float aabb_min[3];
    float aabb_max[3];
    int32_t x0, x1;
    int32_t z0, z1;
    bool empty;
};

inline void compute_hf_query_bounds(const HeightFieldObstacle* obs,
                                    const HFContext& ctx,
                                    const void* shape,
                                    const JoltRMat44* shape_xform,
                                    const CollideShapeSettings* settings,
                                    const Mat3f& R_hf,
                                    bool is_identity_rot,
                                    const float t_in_hf[3],
                                    HFLocalQueryBounds& out,
                                    float* out_cap_axis = nullptr) noexcept {
    const auto* raw = static_cast<const uint8_t*>(shape);
    const uint8_t sub_type = raw[0x19];
    const float sep = settings->max_separation_distance;
    float unscaled_min[3], unscaled_max[3];

    if (sub_type == 0u) {
        const float ext = read_f32(raw, 0x2c) + sep;
        for (int a = 0; a < 3; ++a) {
            unscaled_min[a] = t_in_hf[a] - ext;
            unscaled_max[a] = t_in_hf[a] + ext;
        }
    } else if (sub_type == 3u) {
        const float ext = read_f32(raw, 0x2c) + sep;
        const float hh = read_f32(raw, 0x30);
        float rc1[3];
        if (is_identity_rot) {
            rc1[0] = shape_xform->col1[0];
            rc1[1] = shape_xform->col1[1];
            rc1[2] = shape_xform->col1[2];
        } else {
            mat3_mul_t_v(R_hf, shape_xform->col1, rc1);
        }
        if (out_cap_axis != nullptr) {
            out_cap_axis[0] = rc1[0];
            out_cap_axis[1] = rc1[1];
            out_cap_axis[2] = rc1[2];
        }
        for (int a = 0; a < 3; ++a) {
            const float e = hh * fabs_f(rc1[a]) + ext;
            unscaled_min[a] = t_in_hf[a] - e;
            unscaled_max[a] = t_in_hf[a] + e;
        }
    } else {
        const auto* vt = *reinterpret_cast<const uintptr_t* const*>(shape);
        auto get_bounds = reinterpret_cast<GetLocalBoundsFn>(vt[4]);
        JoltAABox box;
        get_bounds(&box, shape);
        const float lmin[3] = { box.min_v[0] - sep, box.min_v[1] - sep, box.min_v[2] - sep };
        const float lmax[3] = { box.max_v[0] + sep, box.max_v[1] + sep, box.max_v[2] + sep };

        float rc0[3], rc1[3], rc2[3];
        mat3_mul_t_v(R_hf, shape_xform->col0, rc0);
        mat3_mul_t_v(R_hf, shape_xform->col1, rc1);
        mat3_mul_t_v(R_hf, shape_xform->col2, rc2);

        const float lcen[3] = {
            0.5f * (lmin[0] + lmax[0]),
            0.5f * (lmin[1] + lmax[1]),
            0.5f * (lmin[2] + lmax[2]),
        };
        const float lext[3] = {
            0.5f * (lmax[0] - lmin[0]),
            0.5f * (lmax[1] - lmin[1]),
            0.5f * (lmax[2] - lmin[2]),
        };
        for (int a = 0; a < 3; ++a) {
            const float c = t_in_hf[a] + rc0[a] * lcen[0] + rc1[a] * lcen[1] + rc2[a] * lcen[2];
            const float e = fabs_f(rc0[a]) * lext[0] + fabs_f(rc1[a]) * lext[1] + fabs_f(rc2[a]) * lext[2];
            unscaled_min[a] = c - e;
            unscaled_max[a] = c + e;
        }
    }

    for (int a = 0; a < 3; ++a) {
        const float inv_s = 1.0f / obs->scale[a];
        const float v0 = unscaled_min[a] * inv_s;
        const float v1 = unscaled_max[a] * inv_s;
        out.aabb_min[a] = (v0 < v1) ? v0 : v1;
        out.aabb_max[a] = (v0 > v1) ? v0 : v1;
    }
    const float pad_x = 0.01f * fabs_f(obs->step_x);
    const float pad_z = 0.01f * fabs_f(obs->step_z);
    out.aabb_min[0] -= pad_x;
    out.aabb_max[0] += pad_x;
    out.aabb_min[2] -= pad_z;
    out.aabb_max[2] += pad_z;

    const float fx0 = (out.aabb_min[0] - obs->origin_x) / obs->step_x;
    const float fx1 = (out.aabb_max[0] - obs->origin_x) / obs->step_x;
    const float fz0 = (out.aabb_min[2] - obs->origin_z) / obs->step_z;
    const float fz1 = (out.aabb_max[2] - obs->origin_z) / obs->step_z;

    int32_t x0 = floor_i32((fx0 < fx1) ? fx0 : fx1);
    int32_t x1 = floor_i32((fx0 > fx1) ? fx0 : fx1);
    int32_t z0 = floor_i32((fz0 < fz1) ? fz0 : fz1);
    int32_t z1 = floor_i32((fz0 > fz1) ? fz0 : fz1);

    const int32_t max_cell = static_cast<int32_t>(ctx.sample_count) - 2;
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 > max_cell) x1 = max_cell;
    if (z1 > max_cell) z1 = max_cell;

    out.x0 = x0;
    out.x1 = x1;
    out.z0 = z0;
    out.z1 = z1;
    out.empty = (x0 > x1) || (z0 > z1);
}

// Conservative RangeBlock Y-cull for cells in block (bx, bz) (checks neighbor blocks +1 for seam vertices).
inline bool block_culled_by_range_y(const HFContext& ctx,
                                    uint32_t bx,
                                    uint32_t bz,
                                    float query_min_y,
                                    float query_max_y) noexcept {
    uint16_t mn = 0xffffu;
    uint16_t mx = 0u;
    const uint32_t bx1 = (bx + 1u < ctx.num_blocks) ? (bx + 1u) : bx;
    const uint32_t bz1 = (bz + 1u < ctx.num_blocks) ? (bz + 1u) : bz;

    const uint32_t bxs[2] = { bx, bx1 };
    const uint32_t bzs[2] = { bz, bz1 };
    for (int iz = 0; iz < 2; ++iz) {
        if (iz == 1 && bzs[1] == bzs[0]) continue;
        for (int ix = 0; ix < 2; ++ix) {
            if (ix == 1 && bxs[1] == bxs[0]) continue;
            uint16_t bmin = 0, bmax = 0;
            read_hf_block_minmax(ctx, bxs[ix], bzs[iz], bmin, bmax);
            if (bmin != 0xffffu) {
                if (bmin < mn) mn = bmin;
                if (bmax > mx) mx = bmax;
            }
        }
    }
    if (mn == 0xffffu) {
        return true;  // Entire block + right/bottom seam is empty (all no-collision).
    }
    const float y0 = ctx.hf->offset[1] + ctx.hf->scale[1] * static_cast<float>(mn);
    const float y1 = ctx.hf->offset[1] + ctx.hf->scale[1] * static_cast<float>(mx);
    const float blk_min = (y0 < y1) ? y0 : y1;
    const float blk_max = (y0 > y1) ? y0 : y1;
    return (blk_max < query_min_y) || (blk_min > query_max_y);
}

// Exact Voronoi closest point from ORIGIN (0,0,0) to triangle (a, b, c) in float32,
// returning Jolt's 3-bit vertex mask `set` (bit 0 = a, bit 1 = b, bit 2 = c; 7 = interior).
inline uint32_t closest_point_origin_to_tri_set(const float a[3],
                                                     const float b[3],
                                                     const float c[3],
                                                     float out[3]) noexcept {
    const float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    const float ac[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };

    // ap = -a
    const float d1 = -(ab[0] * a[0] + ab[1] * a[1] + ab[2] * a[2]);
    const float d2 = -(ac[0] * a[0] + ac[1] * a[1] + ac[2] * a[2]);
    if (d1 <= 0.0f && d2 <= 0.0f) {
        out[0] = a[0]; out[1] = a[1]; out[2] = a[2];
        return 1u;
    }

    // bp = -b
    const float d3 = -(ab[0] * b[0] + ab[1] * b[1] + ab[2] * b[2]);
    const float d4 = -(ac[0] * b[0] + ac[1] * b[1] + ac[2] * b[2]);
    if (d3 >= 0.0f && d4 <= d3) {
        out[0] = b[0]; out[1] = b[1]; out[2] = b[2];
        return 2u;
    }

    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float denom = d1 - d3;
        const float v = (denom != 0.0f) ? (d1 / denom) : 0.0f;
        out[0] = a[0] + v * ab[0];
        out[1] = a[1] + v * ab[1];
        out[2] = a[2] + v * ab[2];
        return 3u;
    }

    // cp = -c
    const float d5 = -(ab[0] * c[0] + ab[1] * c[1] + ab[2] * c[2]);
    const float d6 = -(ac[0] * c[0] + ac[1] * c[1] + ac[2] * c[2]);
    if (d6 >= 0.0f && d5 <= d6) {
        out[0] = c[0]; out[1] = c[1]; out[2] = c[2];
        return 4u;
    }

    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float denom = d2 - d6;
        const float w = (denom != 0.0f) ? (d2 / denom) : 0.0f;
        out[0] = a[0] + w * ac[0];
        out[1] = a[1] + w * ac[1];
        out[2] = a[2] + w * ac[2];
        return 5u;
    }

    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float num = d4 - d3;
        const float denom = num + (d5 - d6);
        const float w = (denom != 0.0f) ? (num / denom) : 0.0f;
        out[0] = b[0] + w * (c[0] - b[0]);
        out[1] = b[1] + w * (c[1] - b[1]);
        out[2] = b[2] + w * (c[2] - b[2]);
        return 6u;
    }

    const float sum = va + vb + vc;
    const float inv = (sum != 0.0f) ? (1.0f / sum) : 0.0f;
    const float v = vb * inv;
    const float w = vc * inv;
    out[0] = a[0] + ab[0] * v + ac[0] * w;
    out[1] = a[1] + ab[1] * v + ac[1] * w;
    out[2] = a[2] + ab[2] * v + ac[2] * w;
    return 7u;
}

inline uint32_t closest_point_pt_to_tri_set(const float p[3],
                                                 const float v0[3],
                                                 const float v1[3],
                                                 const float v2[3],
                                                 float out[3]) noexcept {
    const float a[3] = { v0[0] - p[0], v0[1] - p[1], v0[2] - p[2] };
    const float b[3] = { v1[0] - p[0], v1[1] - p[1], v1[2] - p[2] };
    const float c[3] = { v2[0] - p[0], v2[1] - p[1], v2[2] - p[2] };
    float q[3];
    const uint32_t set = closest_point_origin_to_tri_set(a, b, c, q);
    out[0] = p[0] + q[0];
    out[1] = p[1] + q[1];
    out[2] = p[2] + q[2];
    return set;
}

// Exact closest points between segment [p0, p1] and segment [q0, q1] (Ericson §5.1.9).
inline float closest_seg_seg(const float p0[3], const float p1[3],
                             const float q0[3], const float q1[3],
                             float cp_p[3], float cp_q[3], float& out_t) noexcept {
    const float d1[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
    const float d2[3] = { q1[0] - q0[0], q1[1] - q0[1], q1[2] - q0[2] };
    const float r[3]  = { p0[0] - q0[0], p0[1] - q0[1], p0[2] - q0[2] };
    const float a = f3_dot(d1, d1);
    const float e = f3_dot(d2, d2);
    const float f = f3_dot(d2, r);

    float s = 0.0f, t = 0.0f;
    if (a <= 1.0e-12f && e <= 1.0e-12f) {
        s = 0.0f;
        t = 0.0f;
    } else if (a <= 1.0e-12f) {
        s = 0.0f;
        t = f / e;
        if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
    } else {
        const float c = f3_dot(d1, r);
        if (e <= 1.0e-12f) {
            t = 0.0f;
            s = -c / a;
            if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f;
        } else {
            const float b = f3_dot(d1, d2);
            const float denom = a * e - b * b;
            if (denom > 1.0e-14f) {
                s = (b * f - c * e) / denom;
                if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f;
            } else {
                s = 0.0f;
            }
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = -c / a;
                if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f;
            } else if (t > 1.0f) {
                t = 1.0f;
                s = (b - c) / a;
                if (s < 0.0f) s = 0.0f; else if (s > 1.0f) s = 1.0f;
            }
        }
    }

    cp_p[0] = p0[0] + d1[0] * s;
    cp_p[1] = p0[1] + d1[1] * s;
    cp_p[2] = p0[2] + d1[2] * s;
    cp_q[0] = q0[0] + d2[0] * t;
    cp_q[1] = q0[1] + d2[1] * t;
    cp_q[2] = q0[2] + d2[2] * t;
    out_t = t;
    const float dx = cp_q[0] - cp_p[0];
    const float dy = cp_q[1] - cp_p[1];
    const float dz = cp_q[2] - cp_p[2];
    return dx * dx + dy * dy + dz * dz;
}

// Exact analytic closest point between segment [p0, p1] and triangle (v0, v1, v2).
// Returns squared distance (0.0f if segment intersects triangle), closest points on segment & triangle,
// and 3-bit triangle feature mask `tri_set` (1..7).
inline float closest_seg_tri(const float p0[3], const float p1[3],
                             const float v0[3], const float v1[3], const float v2[3],
                             const float tri_n[3],
                             float d0, float d1,
                             float out_seg[3], float out_tri[3],
                             uint32_t& out_set) noexcept {
    // 1. Check segment-plane intersection inside triangle (dist == 0).
    if ((d0 <= 0.0f && d1 >= 0.0f) || (d0 >= 0.0f && d1 <= 0.0f)) {
        const float denom = d0 - d1;
        if (fabs_f(denom) > 1.0e-12f) {
            const float s = d0 / denom;
            const float hit[3] = {
                p0[0] + s * (p1[0] - p0[0]),
                p0[1] + s * (p1[1] - p0[1]),
                p0[2] + s * (p1[2] - p0[2]),
            };
            // Barycentric interior test via edge cross products against tri_n.
            const float e0[3] = { v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2] };
            const float h0[3] = { hit[0] - v0[0], hit[1] - v0[1], hit[2] - v0[2] };
            float c0[3]; f3_cross(e0, h0, c0);
            if (f3_dot(c0, tri_n) >= -1.0e-9f) {
                const float e1[3] = { v2[0] - v1[0], v2[1] - v1[1], v2[2] - v1[2] };
                const float h1[3] = { hit[0] - v1[0], hit[1] - v1[1], hit[2] - v1[2] };
                float c1[3]; f3_cross(e1, h1, c1);
                if (f3_dot(c1, tri_n) >= -1.0e-9f) {
                    const float e2[3] = { v0[0] - v2[0], v0[1] - v2[1], v0[2] - v2[2] };
                    const float h2[3] = { hit[0] - v2[0], hit[1] - v2[1], hit[2] - v2[2] };
                    float c2[3]; f3_cross(e2, h2, c2);
                    if (f3_dot(c2, tri_n) >= -1.0e-9f) {
                        out_seg[0] = hit[0]; out_seg[1] = hit[1]; out_seg[2] = hit[2];
                        out_tri[0] = hit[0]; out_tri[1] = hit[1]; out_tri[2] = hit[2];
                        out_set = 7u;
                        return 0.0f;
                    }
                }
            }
        }
    }

    // 2. Endpoint p0 -> triangle.
    float q[3];
    uint32_t set = closest_point_pt_to_tri_set(p0, v0, v1, v2, q);
    float best_d2 = (q[0] - p0[0]) * (q[0] - p0[0]) +
                    (q[1] - p0[1]) * (q[1] - p0[1]) +
                    (q[2] - p0[2]) * (q[2] - p0[2]);
    out_seg[0] = p0[0]; out_seg[1] = p0[1]; out_seg[2] = p0[2];
    out_tri[0] = q[0];  out_tri[1] = q[1];  out_tri[2] = q[2];
    out_set = set;

    // 3. Endpoint p1 -> triangle.
    set = closest_point_pt_to_tri_set(p1, v0, v1, v2, q);
    float d2 = (q[0] - p1[0]) * (q[0] - p1[0]) +
               (q[1] - p1[1]) * (q[1] - p1[1]) +
               (q[2] - p1[2]) * (q[2] - p1[2]);
    if (d2 < best_d2) {
        best_d2 = d2;
        out_seg[0] = p1[0]; out_seg[1] = p1[1]; out_seg[2] = p1[2];
        out_tri[0] = q[0];  out_tri[1] = q[1];  out_tri[2] = q[2];
        out_set = set;
    }

    // 4. Segment vs all 3 triangle edges: (v0,v1)->3, (v1,v2)->6, (v2,v0)->5.
    const float* ev0[3] = { v0, v1, v2 };
    const float* ev1[3] = { v1, v2, v0 };
    static constexpr uint32_t kEdgeSet[3] = { 3u, 6u, 5u };
    static constexpr uint32_t kV0Set[3] = { 1u, 2u, 4u };
    static constexpr uint32_t kV1Set[3] = { 2u, 4u, 1u };
    for (int e = 0; e < 3; ++e) {
        float cp[3], cq[3], t = 0.0f;
        d2 = closest_seg_seg(p0, p1, ev0[e], ev1[e], cp, cq, t);
        if (d2 < best_d2) {
            best_d2 = d2;
            out_seg[0] = cp[0]; out_seg[1] = cp[1]; out_seg[2] = cp[2];
            out_tri[0] = cq[0]; out_tri[1] = cq[1]; out_tri[2] = cq[2];
            out_set = (t <= 1.0e-6f) ? kV0Set[e] : ((t >= 1.0f - 1.0e-6f) ? kV1Set[e] : kEdgeSet[e]);
        }
    }
    return best_d2;
}

inline void build_hf_tri_meta(HFTriMeta& meta,
                              const HeightFieldObstacle* obs,
                              const Mat3f& M_hf_to_rel,
                              bool is_identity_rot,
                              bool is_inside_out,
                              const float v0[3],
                              const float v1[3],
                              const float v2[3],
                              uint8_t ae,
                              uint8_t under_terrain) noexcept {
    meta.obs = obs;
    meta.pad08 = 0u;
    if (is_identity_rot) {
        const float sx = obs->scale[0], sy = obs->scale[1], sz = obs->scale[2];
        meta.v0_rel[0] = sx * v0[0]; meta.v0_rel[1] = sy * v0[1]; meta.v0_rel[2] = sz * v0[2];
        if (!is_inside_out) {
            meta.v1_rel[0] = sx * v1[0]; meta.v1_rel[1] = sy * v1[1]; meta.v1_rel[2] = sz * v1[2];
            meta.v2_rel[0] = sx * v2[0]; meta.v2_rel[1] = sy * v2[1]; meta.v2_rel[2] = sz * v2[2];
            meta.active_edges = ae;
        } else {
            meta.v1_rel[0] = sx * v2[0]; meta.v1_rel[1] = sy * v2[1]; meta.v1_rel[2] = sz * v2[2];
            meta.v2_rel[0] = sx * v1[0]; meta.v2_rel[1] = sy * v1[1]; meta.v2_rel[2] = sz * v1[2];
            meta.active_edges = static_cast<uint8_t>(
                ((ae >> 2) & 1u) | (ae & 2u) | ((ae & 1u) << 2));
        }
    } else {
        mat3_mul_v(M_hf_to_rel, v0, meta.v0_rel);
        if (!is_inside_out) {
            mat3_mul_v(M_hf_to_rel, v1, meta.v1_rel);
            mat3_mul_v(M_hf_to_rel, v2, meta.v2_rel);
            meta.active_edges = ae;
        } else {
            mat3_mul_v(M_hf_to_rel, v2, meta.v1_rel);
            mat3_mul_v(M_hf_to_rel, v1, meta.v2_rel);
            meta.active_edges = static_cast<uint8_t>(
                ((ae >> 2) & 1u) | (ae & 2u) | ((ae & 1u) << 2));
        }
    }
    meta.v0_rel[3] = 0.0f;
    meta.v1_rel[3] = 0.0f;
    meta.v2_rel[3] = 0.0f;
    meta.is_under_terrain = under_terrain;
    static constexpr uint8_t kZero14[14] = {};
    copy_bytes(meta.pad42, kZero14, 14);
}

inline void emit_hf_hit(HitCollector* collector,
                        RawVec<HFTriMeta>* out_tri_meta,
                        CollideShapeResult& res,
                        const HeightFieldObstacle* obs,
                        const Mat3f& M_hf_to_rel,
                        bool is_identity_rot,
                        bool is_inside_out,
                        const float v0[3],
                        const float v1[3],
                        const float v2[3],
                        uint8_t ae,
                        uint8_t under_terrain) noexcept {
    const size_t prev_sz = collector->hits_size;
    auto add_hit = reinterpret_cast<CollectorAddHitFn>(collector->vtable[6]);
    add_hit(collector, &res);
    const size_t new_sz = collector->hits_size;
    if (new_sz > prev_sz && out_tri_meta != nullptr) {
        HFTriMeta meta;
        build_hf_tri_meta(meta, obs, M_hf_to_rel, is_identity_rot, is_inside_out, v0, v1, v2, ae, under_terrain);
        for (size_t k = prev_sz; k < new_sz; ++k) {
            vec_push_back(*out_tri_meta, meta);
        }
    }
}

struct BestAe0CapHit {
    bool has_hit;
    float best_pen;
    float c1_local[3];
    float c2_local[3];
    float axis_local[3];
    float v0[3];
    float v1[3];
    float v2[3];
    uint32_t x;
    uint32_t z;
    uint32_t tri_idx;
};

// Helper for Jolt ActiveEdges::FixNormal (0x1416a7d08..0x1416a7e52).
inline void apply_active_edge_fixup(const float axis_in[3],
                                    const float edge_normal[3],
                                    const float move_dir_local[3],
                                    float axis_out[3]) noexcept {
    const float en_len = sqrt_f(f3_dot(edge_normal, edge_normal));
    if (en_len <= 1.0e-12f) {
        axis_out[0] = axis_in[0]; axis_out[1] = axis_in[1]; axis_out[2] = axis_in[2];
        return;
    }
    // When move_dir == (0,0,0), lhs == 0.0 >= rhs == 0.0 -> always replaces with edge_normal (matches Jolt!).
    const float lhs = f3_dot(axis_in, move_dir_local) * en_len;
    const float rhs = f3_dot(edge_normal, move_dir_local);
    if (lhs >= rhs) {
        axis_out[0] = edge_normal[0];
        axis_out[1] = edge_normal[1];
        axis_out[2] = edge_normal[2];
    } else {
        axis_out[0] = axis_in[0];
        axis_out[1] = axis_in[1];
        axis_out[2] = axis_in[2];
    }
}

inline void test_sphere_triangle(const HeightFieldObstacle* obs,
                                 const HFContext& ctx,
                                 const CollideShapeSettings* settings,
                                 const Mat3f& R_hf,
                                 const Mat3f& M_hf_to_rel,
                                 bool is_identity_rot,
                                 const float hf_pos_rel[3],
                                 const float c_unscaled[3],
                                 const float move_dir_local[3],
                                 float r,
                                 float max_dist_sq,
                                 bool is_inside_out,
                                 uint32_t x,
                                 uint32_t z,
                                 uint32_t tri_idx,
                                 const float v0[3],
                                 const float v1[3],
                                 const float v2[3],
                                 HitCollector* collector,
                                 RawVec<HFTriMeta>* out_tri_meta,
                                 CollideShapeResult& res,
                                 uint64_t& hit_counter) noexcept {
    const float sx = obs->scale[0], sy = obs->scale[1], sz = obs->scale[2];
    const float a[3] = { sx * v0[0] - c_unscaled[0], sy * v0[1] - c_unscaled[1], sz * v0[2] - c_unscaled[2] };
    const float b[3] = { sx * v1[0] - c_unscaled[0], sy * v1[1] - c_unscaled[1], sz * v1[2] - c_unscaled[2] };
    const float d[3] = { sx * v2[0] - c_unscaled[0], sy * v2[1] - c_unscaled[1], sz * v2[2] - c_unscaled[2] };

    const float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    const float ad[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
    float n[3];
    f3_cross(ab, ad, n);
    if (is_inside_out) {
        n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2];
    }

    const float n_dot_a = f3_dot(n, a);
    if (settings->back_face_mode == 0u && n_dot_a > 0.0f) {
        return;
    }

    const float n_len_sq = f3_dot(n, n);
    if (n_dot_a * n_dot_a > max_dist_sq * n_len_sq) {
        return;
    }

    float q[3];
    const uint32_t set = closest_point_origin_to_tri_set(a, b, d, q);
    const float dist_sq = f3_dot(q, q);
    if (dist_sq > max_dist_sq) {
        return;
    }

    const float dist = sqrt_f(dist_sq);
    const float pen = r - dist;
    if (-pen >= collector->early_out_fraction) {
        return;
    }

    float axis_local[3];
    constexpr float kFltMin = 1.17549435e-38f;
    if (dist_sq <= kFltMin) {
        axis_local[0] = 0.0f; axis_local[1] = 1.0f; axis_local[2] = 0.0f;
    } else {
        const float inv = 1.0f / dist;
        axis_local[0] = q[0] * inv;
        axis_local[1] = q[1] * inv;
        axis_local[2] = q[2] * inv;
    }

    const float c1_local[3] = {
        c_unscaled[0] + r * axis_local[0],
        c_unscaled[1] + r * axis_local[1],
        c_unscaled[2] + r * axis_local[2],
    };
    const float c2_local[3] = {
        c_unscaled[0] + q[0],
        c_unscaled[1] + q[1],
        c_unscaled[2] + q[2],
    };

    const uint8_t ae = get_hf_active_edges(ctx, x, z, tri_idx);
    static constexpr uint8_t kSetToEdgeMask[8] = { 0u, 5u, 3u, 1u, 6u, 4u, 2u, 0u };
    if (settings->active_edge_mode == 0u && set != 7u && (kSetToEdgeMask[set] & ae) == 0u) {
        const float en[3] = {
            (n_dot_a > 0.0f) ? n[0] : -n[0],
            (n_dot_a > 0.0f) ? n[1] : -n[1],
            (n_dot_a > 0.0f) ? n[2] : -n[2],
        };
        float fixed[3];
        apply_active_edge_fixup(axis_local, en, move_dir_local, fixed);
        axis_local[0] = fixed[0]; axis_local[1] = fixed[1]; axis_local[2] = fixed[2];
    }

    if (is_identity_rot) {
        res.contact1[0] = hf_pos_rel[0] + c1_local[0];
        res.contact1[1] = hf_pos_rel[1] + c1_local[1];
        res.contact1[2] = hf_pos_rel[2] + c1_local[2];
        res.contact2[0] = hf_pos_rel[0] + c2_local[0];
        res.contact2[1] = hf_pos_rel[1] + c2_local[1];
        res.contact2[2] = hf_pos_rel[2] + c2_local[2];
        res.pen_axis[0] = axis_local[0];
        res.pen_axis[1] = axis_local[1];
        res.pen_axis[2] = axis_local[2];
    } else {
        float c1_rel[3], c2_rel[3], ax_rel[3];
        mat3_mul_v(R_hf, c1_local, c1_rel);
        mat3_mul_v(R_hf, c2_local, c2_rel);
        mat3_mul_v(R_hf, axis_local, ax_rel);
        res.contact1[0] = hf_pos_rel[0] + c1_rel[0];
        res.contact1[1] = hf_pos_rel[1] + c1_rel[1];
        res.contact1[2] = hf_pos_rel[2] + c1_rel[2];
        res.contact2[0] = hf_pos_rel[0] + c2_rel[0];
        res.contact2[1] = hf_pos_rel[1] + c2_rel[1];
        res.contact2[2] = hf_pos_rel[2] + c2_rel[2];
        res.pen_axis[0] = ax_rel[0];
        res.pen_axis[1] = ax_rel[1];
        res.pen_axis[2] = ax_rel[2];
    }
    res.contact1[3] = 0.0f;
    res.contact2[3] = 0.0f;
    res.pen_axis[3] = 0.0f;
    res.pen_depth = pen;
    res.subshape1 = 0xffffffffu;
    res.subshape2 = encode_hf_subshape(ctx, x, z, tri_idx);
    res.body_id2 = obs->body_id;
    res.face1_size = 0u;
    res.face2_size = 0u;

    emit_hf_hit(collector, out_tri_meta, res, obs, M_hf_to_rel, is_identity_rot, is_inside_out, v0, v1, v2, ae, 0u);
    ++hit_counter;
}

inline void test_capsule_triangle(const HeightFieldObstacle* obs,
                                  const HFContext& ctx,
                                  const CollideShapeSettings* settings,
                                  const Mat3f& R_hf,
                                  const Mat3f& M_hf_to_rel,
                                  bool is_identity_rot,
                                  const float hf_pos_rel[3],
                                  const float cap_center[3],
                                  const float p0_unscaled[3],
                                  const float p1_unscaled[3],
                                  const float move_dir_local[3],
                                  float r,
                                  float max_dist_sq,
                                  bool is_inside_out,
                                  uint32_t x,
                                  uint32_t z,
                                  uint32_t tri_idx,
                                  const float v0[3],
                                  const float v1[3],
                                  const float v2[3],
                                  HitCollector* collector,
                                  RawVec<HFTriMeta>* out_tri_meta,
                                  CollideShapeResult& res,
                                  BestAe0CapHit& best_ae0,
                                  uint64_t& hit_counter,
                                  uint64_t& dead_ae0_counter) noexcept {
    const float sx = obs->scale[0], sy = obs->scale[1], sz = obs->scale[2];
    const float t0[3] = { sx * v0[0], sy * v0[1], sz * v0[2] };
    const float t1[3] = { sx * v1[0], sy * v1[1], sz * v1[2] };
    const float t2[3] = { sx * v2[0], sy * v2[1], sz * v2[2] };

    const float e0[3] = { t1[0] - t0[0], t1[1] - t0[1], t1[2] - t0[2] };
    const float e1[3] = { t2[0] - t0[0], t2[1] - t0[1], t2[2] - t0[2] };
    float n[3];
    f3_cross(e0, e1, n);
    if (is_inside_out) {
        n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2];
    }

    // Exact Jolt CollideConvexVsTriangles backface test: dot(tri_n, v0 - cap_center) > 0 rejects!
    const float v0_rel[3] = { t0[0] - cap_center[0], t0[1] - cap_center[1], t0[2] - cap_center[2] };
    const float n_dot_v0 = f3_dot(n, v0_rel);
    if (settings->back_face_mode == 0u && n_dot_v0 > 0.0f) {
        return;
    }

    const float d0 = (p0_unscaled[0] - t0[0]) * n[0] +
                     (p0_unscaled[1] - t0[1]) * n[1] +
                     (p0_unscaled[2] - t0[2]) * n[2];
    const float d1 = (p1_unscaled[0] - t0[0]) * n[0] +
                     (p1_unscaled[1] - t0[1]) * n[1] +
                     (p1_unscaled[2] - t0[2]) * n[2];
    const float n_len_sq = f3_dot(n, n);
    if ((d0 > 0.0f && d1 > 0.0f) || (d0 < 0.0f && d1 < 0.0f)) {
        const float d_min = (fabs_f(d0) < fabs_f(d1)) ? d0 : d1;
        if (d_min * d_min > max_dist_sq * n_len_sq) {
            return;
        }
    }

    // Analytic exact segment [p0, p1] vs triangle (t0, t1, t2).
    float cp_seg[3], cp_tri[3];
    uint32_t tri_set = 7u;
    const float dist_sq = closest_seg_tri(p0_unscaled, p1_unscaled, t0, t1, t2, n, d0, d1, cp_seg, cp_tri, tri_set);
    if (dist_sq > max_dist_sq) {
        return;
    }

    const uint8_t ae = get_hf_active_edges(ctx, x, z, tri_idx);

    float pen = 0.0f;
    float axis_local[3];
    float c1_local[3];
    float c2_local[3];

    if (dist_sq > 1.0e-12f) {
        const float dist = sqrt_f(dist_sq);
        const float inv = 1.0f / dist;
        axis_local[0] = (cp_tri[0] - cp_seg[0]) * inv;
        axis_local[1] = (cp_tri[1] - cp_seg[1]) * inv;
        axis_local[2] = (cp_tri[2] - cp_seg[2]) * inv;

        const float cp_side = (cp_seg[0] - t0[0]) * n[0] +
                              (cp_seg[1] - t0[1]) * n[1] +
                              (cp_seg[2] - t0[2]) * n[2];
        if (cp_side < 0.0f && f3_dot(axis_local, n) > 0.0f) {
            if (ae == 0u) {
                ++dead_ae0_counter;
                return;
            }
            const float n_len = sqrt_f(n_len_sq);
            if (n_len <= 1.0e-12f) {
                return;
            }
            const float inv_n = 1.0f / n_len;
            const float n_out[3] = { n[0] * inv_n, n[1] * inv_n, n[2] * inv_n };
            pen = r + dist;
            if (-pen >= collector->early_out_fraction) {
                return;
            }
            axis_local[0] = -n_out[0];
            axis_local[1] = -n_out[1];
            axis_local[2] = -n_out[2];
            c1_local[0] = cp_seg[0] - r * n_out[0];
            c1_local[1] = cp_seg[1] - r * n_out[1];
            c1_local[2] = cp_seg[2] - r * n_out[2];
            c2_local[0] = cp_tri[0];
            c2_local[1] = cp_tri[1];
            c2_local[2] = cp_tri[2];
        } else {
            pen = r - dist;
            // Proven 100% dead in ChunkWorker: active_edges == 0 && pen >= 0 is skipped by BOTH SegContact and Wrap!
            if (ae == 0u && pen >= 0.0f) {
                ++dead_ae0_counter;
                return;
            }
            if (-pen >= collector->early_out_fraction) {
                return;
            }
            c1_local[0] = cp_seg[0] + r * axis_local[0];
            c1_local[1] = cp_seg[1] + r * axis_local[1];
            c1_local[2] = cp_seg[2] + r * axis_local[2];
            c2_local[0] = cp_tri[0];
            c2_local[1] = cp_tri[1];
            c2_local[2] = cp_tri[2];

            static constexpr uint8_t kSetToEdgeMask[8] = { 0u, 5u, 3u, 1u, 6u, 4u, 2u, 0u };
            if (settings->active_edge_mode == 0u && ae != 7u) {
                if (ae == 0u || (tri_set != 7u && (kSetToEdgeMask[tri_set] & ae) == 0u)) {
                    const float en[3] = {
                        (n_dot_v0 > 0.0f) ? n[0] : -n[0],
                        (n_dot_v0 > 0.0f) ? n[1] : -n[1],
                        (n_dot_v0 > 0.0f) ? n[2] : -n[2],
                    };
                    float fixed[3];
                    apply_active_edge_fixup(axis_local, en, move_dir_local, fixed);
                    axis_local[0] = fixed[0]; axis_local[1] = fixed[1]; axis_local[2] = fixed[2];
                }
            }
        }
    } else {
        // Core segment intersects triangle (pen >= r > 0).
        if (ae == 0u) {
            ++dead_ae0_counter;
            return;
        }
        const float n_len = sqrt_f(n_len_sq);
        if (n_len <= 1.0e-12f) {
            return;
        }
        const float inv_n = 1.0f / n_len;
        const float n_out[3] = { n[0] * inv_n, n[1] * inv_n, n[2] * inv_n };
        const float dp0 = (t0[0] - p0_unscaled[0]) * n_out[0] +
                          (t0[1] - p0_unscaled[1]) * n_out[1] +
                          (t0[2] - p0_unscaled[2]) * n_out[2];
        const float dp1 = (t0[0] - p1_unscaled[0]) * n_out[0] +
                          (t0[1] - p1_unscaled[1]) * n_out[1] +
                          (t0[2] - p1_unscaled[2]) * n_out[2];
        const float* p_deep = (dp0 >= dp1) ? p0_unscaled : p1_unscaled;
        const float d_deep = (dp0 >= dp1) ? ((dp0 > 0.0f) ? dp0 : 0.0f) : ((dp1 > 0.0f) ? dp1 : 0.0f);
        pen = d_deep + r;
        if (-pen >= collector->early_out_fraction) {
            return;
        }
        axis_local[0] = -n_out[0];
        axis_local[1] = -n_out[1];
        axis_local[2] = -n_out[2];
        c1_local[0] = p_deep[0] - r * n_out[0];
        c1_local[1] = p_deep[1] - r * n_out[1];
        c1_local[2] = p_deep[2] - r * n_out[2];
        c2_local[0] = p_deep[0] + d_deep * n_out[0];
        c2_local[1] = p_deep[1] + d_deep * n_out[1];
        c2_local[2] = p_deep[2] + d_deep * n_out[2];
    }

    if (ae == 0u) {
        if (!best_ae0.has_hit || pen > best_ae0.best_pen) {
            if (best_ae0.has_hit) {
                ++dead_ae0_counter;
            }
            best_ae0.has_hit = true;
            best_ae0.best_pen = pen;
            best_ae0.c1_local[0] = c1_local[0]; best_ae0.c1_local[1] = c1_local[1]; best_ae0.c1_local[2] = c1_local[2];
            best_ae0.c2_local[0] = c2_local[0]; best_ae0.c2_local[1] = c2_local[1]; best_ae0.c2_local[2] = c2_local[2];
            best_ae0.axis_local[0] = axis_local[0]; best_ae0.axis_local[1] = axis_local[1]; best_ae0.axis_local[2] = axis_local[2];
            best_ae0.v0[0] = v0[0]; best_ae0.v0[1] = v0[1]; best_ae0.v0[2] = v0[2];
            best_ae0.v1[0] = v1[0]; best_ae0.v1[1] = v1[1]; best_ae0.v1[2] = v1[2];
            best_ae0.v2[0] = v2[0]; best_ae0.v2[1] = v2[1]; best_ae0.v2[2] = v2[2];
            best_ae0.x = x;
            best_ae0.z = z;
            best_ae0.tri_idx = tri_idx;
        } else {
            ++dead_ae0_counter;
        }
        return;
    }

    if (is_identity_rot) {
        res.contact1[0] = hf_pos_rel[0] + c1_local[0];
        res.contact1[1] = hf_pos_rel[1] + c1_local[1];
        res.contact1[2] = hf_pos_rel[2] + c1_local[2];
        res.contact2[0] = hf_pos_rel[0] + c2_local[0];
        res.contact2[1] = hf_pos_rel[1] + c2_local[1];
        res.contact2[2] = hf_pos_rel[2] + c2_local[2];
        res.pen_axis[0] = axis_local[0];
        res.pen_axis[1] = axis_local[1];
        res.pen_axis[2] = axis_local[2];
    } else {
        float c1_rel[3], c2_rel[3], ax_rel[3];
        mat3_mul_v(R_hf, c1_local, c1_rel);
        mat3_mul_v(R_hf, c2_local, c2_rel);
        mat3_mul_v(R_hf, axis_local, ax_rel);
        res.contact1[0] = hf_pos_rel[0] + c1_rel[0];
        res.contact1[1] = hf_pos_rel[1] + c1_rel[1];
        res.contact1[2] = hf_pos_rel[2] + c1_rel[2];
        res.contact2[0] = hf_pos_rel[0] + c2_rel[0];
        res.contact2[1] = hf_pos_rel[1] + c2_rel[1];
        res.contact2[2] = hf_pos_rel[2] + c2_rel[2];
        res.pen_axis[0] = ax_rel[0];
        res.pen_axis[1] = ax_rel[1];
        res.pen_axis[2] = ax_rel[2];
    }
    res.contact1[3] = 0.0f;
    res.contact2[3] = 0.0f;
    res.pen_axis[3] = 0.0f;
    res.pen_depth = pen;
    res.subshape1 = 0xffffffffu;
    res.subshape2 = encode_hf_subshape(ctx, x, z, tri_idx);
    res.body_id2 = obs->body_id;
    res.face1_size = 0u;
    res.face2_size = 0u;

    emit_hf_hit(collector, out_tri_meta, res, obs, M_hf_to_rel, is_identity_rot, is_inside_out, v0, v1, v2, ae, 0u);
    ++hit_counter;
}

}  // namespace

extern "C" {

// Native O(1)-bit-unpack + RangeBlock-culled replacement for HasActiveHFEdgeInAABB (0x14132a8e0 / 0x14139dae0).
DT_MS_ABI uint8_t dt_chain_has_active_hf_edge(const HeightFieldObstacle* obs,
                                                   const void* shape,
                                                   const JoltRMat44* shape_xform,
                                                   const CollideShapeSettings* settings,
                                                   const DVec3* base_offset) {
    __atomic_fetch_add(&dt_chain_state.hf_has_edge_calls, 1u, __ATOMIC_RELAXED);
    if (obs == nullptr || shape == nullptr || shape_xform == nullptr ||
        settings == nullptr || base_offset == nullptr) {
        return 0u;
    }
    HFContext ctx;
    init_hf_context(obs, ctx);
    if (!ctx.valid) {
        return 0u;
    }

    const bool is_identity_rot =
        (obs->rot.v[0] == 0.0f && obs->rot.v[1] == 0.0f && obs->rot.v[2] == 0.0f);
    Mat3f R_hf;
    if (!is_identity_rot) {
        quat_to_mat3(obs->rot.v, R_hf);
    }
    const float hf_pos_rel[3] = {
        static_cast<float>(obs->pos.v[0] - base_offset->v[0]),
        static_cast<float>(obs->pos.v[1] - base_offset->v[1]),
        static_cast<float>(obs->pos.v[2] - base_offset->v[2]),
    };
    const float shape_pos_rel[3] = {
        static_cast<float>(shape_xform->pos[0] - base_offset->v[0]),
        static_cast<float>(shape_xform->pos[1] - base_offset->v[1]),
        static_cast<float>(shape_xform->pos[2] - base_offset->v[2]),
    };

    float delta_pos[3];
    f3_sub(shape_pos_rel, hf_pos_rel, delta_pos);
    float t_in_hf[3];
    if (is_identity_rot) {
        t_in_hf[0] = delta_pos[0];
        t_in_hf[1] = delta_pos[1];
        t_in_hf[2] = delta_pos[2];
    } else {
        mat3_mul_t_v(R_hf, delta_pos, t_in_hf);
    }

    HFLocalQueryBounds qb;
    compute_hf_query_bounds(obs, ctx, shape, shape_xform, settings, R_hf, is_identity_rot, t_in_hf, qb);
    if (qb.empty) {
        return 0u;
    }

    const uint32_t bs = ctx.block_size;
    const uint32_t bx0 = ctx.pow2_block ? (static_cast<uint32_t>(qb.x0) >> ctx.block_shift)
                                             : (static_cast<uint32_t>(qb.x0) / bs);
    const uint32_t bx1 = ctx.pow2_block ? (static_cast<uint32_t>(qb.x1) >> ctx.block_shift)
                                             : (static_cast<uint32_t>(qb.x1) / bs);
    const uint32_t bz0 = ctx.pow2_block ? (static_cast<uint32_t>(qb.z0) >> ctx.block_shift)
                                             : (static_cast<uint32_t>(qb.z0) / bs);
    const uint32_t bz1 = ctx.pow2_block ? (static_cast<uint32_t>(qb.z1) >> ctx.block_shift)
                                             : (static_cast<uint32_t>(qb.z1) / bs);

    uint64_t blocks_culled = 0u;
    for (uint32_t bz = bz0; bz <= bz1; ++bz) {
        const uint32_t cz0 = (bz * bs > static_cast<uint32_t>(qb.z0)) ? (bz * bs) : static_cast<uint32_t>(qb.z0);
        const uint32_t cz1_raw = (bz + 1u) * bs - 1u;
        const uint32_t cz1 = (cz1_raw < static_cast<uint32_t>(qb.z1)) ? cz1_raw : static_cast<uint32_t>(qb.z1);

        for (uint32_t bx = bx0; bx <= bx1; ++bx) {
            if (block_culled_by_range_y(ctx, bx, bz, qb.aabb_min[1], qb.aabb_max[1])) {
                ++blocks_culled;
                continue;
            }
            const uint32_t cx0 = (bx * bs > static_cast<uint32_t>(qb.x0)) ? (bx * bs) : static_cast<uint32_t>(qb.x0);
            const uint32_t cx1_raw = (bx + 1u) * bs - 1u;
            const uint32_t cx1 = (cx1_raw < static_cast<uint32_t>(qb.x1)) ? cx1_raw : static_cast<uint32_t>(qb.x1);

            for (uint32_t z = cz0; z <= cz1; ++z) {
                for (uint32_t x = cx0; x <= cx1; ++x) {
                    const uint8_t ae0 = get_hf_active_edges(ctx, x, z, 0u);
                    const uint8_t ae1 = (ae0 != 0u) ? 0u : get_hf_active_edges(ctx, x, z, 1u);
                    if (ae0 == 0u && ae1 == 0u) {
                        continue;
                    }
                    if (read_hf_sample(ctx, x, z) == ctx.sample_mask ||
                        read_hf_sample(ctx, x + 1u, z + 1u) == ctx.sample_mask) {
                        continue;
                    }
                    if (ae0 != 0u && read_hf_sample(ctx, x, z + 1u) != ctx.sample_mask) {
                        if (blocks_culled > 0u) {
                            __atomic_fetch_add(&dt_chain_state.hf_range_blocks_culled, blocks_culled, __ATOMIC_RELAXED);
                        }
                        return 1u;
                    }
                    const uint8_t ae1_final = (ae0 != 0u) ? get_hf_active_edges(ctx, x, z, 1u) : ae1;
                    if (ae1_final != 0u && read_hf_sample(ctx, x + 1u, z) != ctx.sample_mask) {
                        if (blocks_culled > 0u) {
                            __atomic_fetch_add(&dt_chain_state.hf_range_blocks_culled, blocks_culled, __ATOMIC_RELAXED);
                        }
                        return 1u;
                    }
                }
            }
        }
    }
    if (blocks_culled > 0u) {
        __atomic_fetch_add(&dt_chain_state.hf_range_blocks_culled, blocks_culled, __ATOMIC_RELAXED);
    }
    return 0u;
}

// Native zero-sort, zero-GJK/EPA, RangeBlock + per-cell Y-culled replacement for
// CollideShapeVsHeightField (0x141327b70 / 0x14139ad70; callers 0x1413177aa & 0x14131a418).
DT_MS_ABI void dt_chain_collide_shape_vs_hf(const HeightFieldObstacle* obs,
                                            const void* shape,
                                            const JoltRMat44* shape_xform,
                                            const CollideShapeSettings* settings,
                                            const DVec3* base_offset,
                                            float max_under_terrain_depth,
                                            HitCollector* collector,
                                            RawVec<HFTriMeta>* out_tri_meta,
                                            void* cell_scratch) {
    __atomic_fetch_add(&dt_chain_state.hf_collide_calls, 1u, __ATOMIC_RELAXED);
    if (obs == nullptr || shape == nullptr || shape_xform == nullptr ||
        settings == nullptr || base_offset == nullptr || collector == nullptr) {
        return;
    }

    const auto* raw_shape = static_cast<const uint8_t*>(shape);
    const uint8_t sub_type = raw_shape[0x19];
    if (sub_type != 0u && sub_type != 3u) {
        dt_stock_collide_shape_vs_hf(obs, shape, shape_xform, settings, base_offset,
                                     max_under_terrain_depth, collector, out_tri_meta, cell_scratch);
        return;
    }

    HFContext ctx;
    init_hf_context(obs, ctx);
    if (!ctx.valid) {
        return;
    }

    const bool is_identity_rot =
        (obs->rot.v[0] == 0.0f && obs->rot.v[1] == 0.0f && obs->rot.v[2] == 0.0f);
    Mat3f R_hf;
    Mat3f M_hf_to_rel;
    if (!is_identity_rot) {
        quat_to_mat3(obs->rot.v, R_hf);
        for (int r = 0; r < 3; ++r) {
            M_hf_to_rel.c0[r] = R_hf.c0[r] * obs->scale[0];
            M_hf_to_rel.c1[r] = R_hf.c1[r] * obs->scale[1];
            M_hf_to_rel.c2[r] = R_hf.c2[r] * obs->scale[2];
        }
    }

    const int neg_bits = (obs->scale[0] < 0.0f ? 1 : 0) +
                         (obs->scale[1] < 0.0f ? 1 : 0) +
                         (obs->scale[2] < 0.0f ? 1 : 0);
    const bool is_inside_out = ((neg_bits & 1) != 0);

    const float hf_pos_rel[3] = {
        static_cast<float>(obs->pos.v[0] - base_offset->v[0]),
        static_cast<float>(obs->pos.v[1] - base_offset->v[1]),
        static_cast<float>(obs->pos.v[2] - base_offset->v[2]),
    };
    const float shape_pos_rel[3] = {
        static_cast<float>(shape_xform->pos[0] - base_offset->v[0]),
        static_cast<float>(shape_xform->pos[1] - base_offset->v[1]),
        static_cast<float>(shape_xform->pos[2] - base_offset->v[2]),
    };

    float delta_pos[3];
    f3_sub(shape_pos_rel, hf_pos_rel, delta_pos);
    float c_unscaled[3];
    float move_dir_local[3];
    if (is_identity_rot) {
        c_unscaled[0] = delta_pos[0];
        c_unscaled[1] = delta_pos[1];
        c_unscaled[2] = delta_pos[2];
        move_dir_local[0] = settings->active_edge_move_dir[0];
        move_dir_local[1] = settings->active_edge_move_dir[1];
        move_dir_local[2] = settings->active_edge_move_dir[2];
    } else {
        mat3_mul_t_v(R_hf, delta_pos, c_unscaled);
        mat3_mul_t_v(R_hf, settings->active_edge_move_dir, move_dir_local);
    }

    float axis_unscaled[3] = { 0.0f, 1.0f, 0.0f };
    HFLocalQueryBounds qb;
    compute_hf_query_bounds(obs, ctx, shape, shape_xform, settings, R_hf, is_identity_rot, c_unscaled, qb,
                            (sub_type == 3u) ? axis_unscaled : nullptr);

    const float r = read_f32(raw_shape, 0x2c);
    const float max_dist = r + settings->max_separation_distance;
    const float max_dist_sq = max_dist * max_dist;

    float cap_p0[3] = { 0.0f, 0.0f, 0.0f };
    float cap_p1[3] = { 0.0f, 0.0f, 0.0f };
    bool has_cap_xz_line = false;
    float cap_ln_x = 0.0f, cap_ln_z = 0.0f, cap_ln_c = 0.0f, cap_cell_half_proj = 0.0f;
    if (sub_type == 3u) {
        const float hh = read_f32(raw_shape, 0x30);
        cap_p0[0] = c_unscaled[0] - hh * axis_unscaled[0];
        cap_p0[1] = c_unscaled[1] - hh * axis_unscaled[1];
        cap_p0[2] = c_unscaled[2] - hh * axis_unscaled[2];
        cap_p1[0] = c_unscaled[0] + hh * axis_unscaled[0];
        cap_p1[1] = c_unscaled[1] + hh * axis_unscaled[1];
        cap_p1[2] = c_unscaled[2] + hh * axis_unscaled[2];

        const float dx = cap_p1[0] - cap_p0[0];
        const float dz = cap_p1[2] - cap_p0[2];
        const float len2d = sqrt_f(dx * dx + dz * dz);
        if (len2d > 1.0e-5f) {
            const float inv_l = 1.0f / len2d;
            cap_ln_x = -dz * inv_l;
            cap_ln_z = dx * inv_l;
            cap_ln_c = cap_ln_x * cap_p0[0] + cap_ln_z * cap_p0[2];
            const float cell_hx = 0.5f * fabs_f(obs->scale[0] * obs->hf->scale[0]);
            const float cell_hz = 0.5f * fabs_f(obs->scale[2] * obs->hf->scale[2]);
            cap_cell_half_proj = fabs_f(cap_ln_x) * cell_hx + fabs_f(cap_ln_z) * cell_hz + max_dist + 1.0e-4f;
            has_cap_xz_line = true;
        }
    }

    const void* prev_context = collector->context;
    collector->context = obs;
    CollideShapeResult res;  // Header fields initialized per emitted hit (zero 1 KB face memset).
    BestAe0CapHit best_ae0;
    best_ae0.has_hit = false;
    best_ae0.best_pen = -1.0e30f;

    uint64_t blocks_culled = 0u;
    uint64_t cells_culled = 0u;
    uint64_t sphere_hits = 0u;
    uint64_t cap_hits = 0u;
    uint64_t dead_ae0 = 0u;

    if (!qb.empty) {
        const float q_min_y = qb.aabb_min[1];
        const float q_max_y = qb.aabb_max[1];
        const float ox = obs->hf->offset[0];
        const float oz = obs->hf->offset[2];
        const float hsx = obs->hf->scale[0];
        const float hsz = obs->hf->scale[2];

        const uint32_t bs = ctx.block_size;
        const uint32_t bx0 = ctx.pow2_block ? (static_cast<uint32_t>(qb.x0) >> ctx.block_shift)
                                                 : (static_cast<uint32_t>(qb.x0) / bs);
        const uint32_t bx1 = ctx.pow2_block ? (static_cast<uint32_t>(qb.x1) >> ctx.block_shift)
                                                 : (static_cast<uint32_t>(qb.x1) / bs);
        const uint32_t bz0 = ctx.pow2_block ? (static_cast<uint32_t>(qb.z0) >> ctx.block_shift)
                                                 : (static_cast<uint32_t>(qb.z0) / bs);
        const uint32_t bz1 = ctx.pow2_block ? (static_cast<uint32_t>(qb.z1) >> ctx.block_shift)
                                                 : (static_cast<uint32_t>(qb.z1) / bs);

        // Rolling 2-row vertex Y cache for fast patches up to 64 cells wide (decodes each vertex ONCE!).
        constexpr uint32_t kRowCacheMax = 65u;
        float row_y[2][kRowCacheMax];
        uint8_t row_ok[2][kRowCacheMax];

        for (uint32_t bz = bz0; bz <= bz1; ++bz) {
            const uint32_t cz0 = (bz * bs > static_cast<uint32_t>(qb.z0)) ? (bz * bs) : static_cast<uint32_t>(qb.z0);
            const uint32_t cz1_raw = (bz + 1u) * bs - 1u;
            const uint32_t cz1 = (cz1_raw < static_cast<uint32_t>(qb.z1)) ? cz1_raw : static_cast<uint32_t>(qb.z1);

            for (uint32_t bx = bx0; bx <= bx1; ++bx) {
                if (block_culled_by_range_y(ctx, bx, bz, q_min_y, q_max_y)) {
                    ++blocks_culled;
                    continue;
                }
                const uint32_t cx0 = (bx * bs > static_cast<uint32_t>(qb.x0)) ? (bx * bs) : static_cast<uint32_t>(qb.x0);
                const uint32_t cx1_raw = (bx + 1u) * bs - 1u;
                const uint32_t cx1 = (cx1_raw < static_cast<uint32_t>(qb.x1)) ? cx1_raw : static_cast<uint32_t>(qb.x1);
                const uint32_t nvx = (cx1 - cx0) + 2u;
                const bool use_row_cache = (nvx <= kRowCacheMax);

                uint32_t cur_slot = 0u;
                if (use_row_cache) {
                    for (uint32_t k = 0u; k < nvx; ++k) {
                        row_ok[0][k] = decode_hf_vertex_y(ctx, cx0 + k, cz0, row_y[0][k]) ? 1u : 0u;
                    }
                }

                for (uint32_t z = cz0; z <= cz1; ++z) {
                    const uint32_t nxt_slot = cur_slot ^ 1u;
                    if (use_row_cache) {
                        for (uint32_t k = 0u; k < nvx; ++k) {
                            row_ok[nxt_slot][k] = decode_hf_vertex_y(ctx, cx0 + k, z + 1u, row_y[nxt_slot][k]) ? 1u : 0u;
                        }
                    }

                    const float fz0 = oz + hsz * static_cast<float>(z);
                    const float fz1 = oz + hsz * static_cast<float>(z + 1u);
                    const float cz_term = has_cap_xz_line
                        ? (cap_ln_z * (obs->scale[2] * (fz0 + 0.5f * hsz)) - cap_ln_c)
                        : 0.0f;
                    float sph_dz_sq = 0.0f;
                    if (sub_type == 0u) {
                        const float uz0 = obs->scale[2] * fz0;
                        const float uz1 = obs->scale[2] * fz1;
                        const float cz_lo = (uz0 < uz1) ? uz0 : uz1;
                        const float cz_hi = (uz0 > uz1) ? uz0 : uz1;
                        const float dz = (c_unscaled[2] < cz_lo) ? (cz_lo - c_unscaled[2])
                                       : ((c_unscaled[2] > cz_hi) ? (c_unscaled[2] - cz_hi) : 0.0f);
                        sph_dz_sq = dz * dz;
                    }

                    for (uint32_t x = cx0; x <= cx1; ++x) {
                        if (sub_type == 0u) {
                            const float ux0 = obs->scale[0] * (ox + hsx * static_cast<float>(x));
                            const float ux1 = obs->scale[0] * (ox + hsx * static_cast<float>(x + 1u));
                            const float cx_lo = (ux0 < ux1) ? ux0 : ux1;
                            const float cx_hi = (ux0 > ux1) ? ux0 : ux1;
                            const float dx = (c_unscaled[0] < cx_lo) ? (cx_lo - c_unscaled[0])
                                           : ((c_unscaled[0] > cx_hi) ? (c_unscaled[0] - cx_hi) : 0.0f);
                            if (dx * dx + sph_dz_sq > max_dist_sq + 1.0e-5f) {
                                ++cells_culled;
                                continue;
                            }
                        } else if (has_cap_xz_line) {
                            const float cx_mid = obs->scale[0] * (ox + hsx * (static_cast<float>(x) + 0.5f));
                            if (fabs_f(cap_ln_x * cx_mid + cz_term) > cap_cell_half_proj) {
                                ++cells_culled;
                                continue;
                            }
                        }
                        float y00 = 0.0f, y10 = 0.0f, y01 = 0.0f, y11 = 0.0f;
                        bool ok00 = false, ok10 = false, ok01 = false, ok11 = false;
                        if (use_row_cache) {
                            const uint32_t k = x - cx0;
                            ok00 = (row_ok[cur_slot][k] != 0u);
                            ok11 = (row_ok[nxt_slot][k + 1u] != 0u);
                            if (!ok00 || !ok11) continue;
                            y00 = row_y[cur_slot][k];
                            y11 = row_y[nxt_slot][k + 1u];
                            ok01 = (row_ok[nxt_slot][k] != 0u);
                            ok10 = (row_ok[cur_slot][k + 1u] != 0u);
                            y01 = row_y[nxt_slot][k];
                            y10 = row_y[cur_slot][k + 1u];
                        } else {
                            ok00 = decode_hf_vertex_y(ctx, x, z, y00);
                            ok11 = decode_hf_vertex_y(ctx, x + 1u, z + 1u, y11);
                            if (!ok00 || !ok11) continue;
                            ok01 = decode_hf_vertex_y(ctx, x, z + 1u, y01);
                            ok10 = decode_hf_vertex_y(ctx, x + 1u, z, y10);
                        }

                        // Per-cell vertical Y-cull across valid corners.
                        float cmin_y = (y00 < y11) ? y00 : y11;
                        float cmax_y = (y00 > y11) ? y00 : y11;
                        if (ok01) {
                            if (y01 < cmin_y) cmin_y = y01;
                            if (y01 > cmax_y) cmax_y = y01;
                        }
                        if (ok10) {
                            if (y10 < cmin_y) cmin_y = y10;
                            if (y10 > cmax_y) cmax_y = y10;
                        }
                        if (cmax_y < q_min_y || cmin_y > q_max_y) {
                            ++cells_culled;
                            continue;
                        }

                        const float fx0 = ox + hsx * static_cast<float>(x);
                        const float fx1 = ox + hsx * static_cast<float>(x + 1u);
                        const float v00[3] = { fx0, y00, fz0 };
                        const float v11[3] = { fx1, y11, fz1 };

                        if (ok01) {
                            const float v01[3] = { fx0, y01, fz1 };
                            if (sub_type == 0u) {
                                test_sphere_triangle(obs, ctx, settings, R_hf, M_hf_to_rel, is_identity_rot, hf_pos_rel,
                                                     c_unscaled, move_dir_local, r, max_dist_sq,
                                                     is_inside_out, x, z, 0u, v00, v01, v11,
                                                     collector, out_tri_meta, res, sphere_hits);
                            } else {
                                test_capsule_triangle(obs, ctx, settings, R_hf, M_hf_to_rel, is_identity_rot, hf_pos_rel,
                                                      c_unscaled, cap_p0, cap_p1, move_dir_local, r, max_dist_sq,
                                                      is_inside_out, x, z, 0u, v00, v01, v11,
                                                      collector, out_tri_meta, res, best_ae0, cap_hits, dead_ae0);
                            }
                        }
                        if (ok10) {
                            const float v10[3] = { fx1, y10, fz0 };
                            if (sub_type == 0u) {
                                test_sphere_triangle(obs, ctx, settings, R_hf, M_hf_to_rel, is_identity_rot, hf_pos_rel,
                                                     c_unscaled, move_dir_local, r, max_dist_sq,
                                                     is_inside_out, x, z, 1u, v00, v11, v10,
                                                     collector, out_tri_meta, res, sphere_hits);
                            } else {
                                test_capsule_triangle(obs, ctx, settings, R_hf, M_hf_to_rel, is_identity_rot, hf_pos_rel,
                                                      c_unscaled, cap_p0, cap_p1, move_dir_local, r, max_dist_sq,
                                                      is_inside_out, x, z, 1u, v00, v11, v10,
                                                      collector, out_tri_meta, res, best_ae0, cap_hits, dead_ae0);
                            }
                        }
                    }
                    cur_slot = nxt_slot;
                }
            }
        }
    }

    if (sub_type == 3u && best_ae0.has_hit) {
        if (is_identity_rot) {
            res.contact1[0] = hf_pos_rel[0] + best_ae0.c1_local[0];
            res.contact1[1] = hf_pos_rel[1] + best_ae0.c1_local[1];
            res.contact1[2] = hf_pos_rel[2] + best_ae0.c1_local[2];
            res.contact2[0] = hf_pos_rel[0] + best_ae0.c2_local[0];
            res.contact2[1] = hf_pos_rel[1] + best_ae0.c2_local[1];
            res.contact2[2] = hf_pos_rel[2] + best_ae0.c2_local[2];
            res.pen_axis[0] = best_ae0.axis_local[0];
            res.pen_axis[1] = best_ae0.axis_local[1];
            res.pen_axis[2] = best_ae0.axis_local[2];
        } else {
            float c1_rel[3], c2_rel[3], ax_rel[3];
            mat3_mul_v(R_hf, best_ae0.c1_local, c1_rel);
            mat3_mul_v(R_hf, best_ae0.c2_local, c2_rel);
            mat3_mul_v(R_hf, best_ae0.axis_local, ax_rel);
            res.contact1[0] = hf_pos_rel[0] + c1_rel[0];
            res.contact1[1] = hf_pos_rel[1] + c1_rel[1];
            res.contact1[2] = hf_pos_rel[2] + c1_rel[2];
            res.contact2[0] = hf_pos_rel[0] + c2_rel[0];
            res.contact2[1] = hf_pos_rel[1] + c2_rel[1];
            res.contact2[2] = hf_pos_rel[2] + c2_rel[2];
            res.pen_axis[0] = ax_rel[0];
            res.pen_axis[1] = ax_rel[1];
            res.pen_axis[2] = ax_rel[2];
        }
        res.contact1[3] = 0.0f;
        res.contact2[3] = 0.0f;
        res.pen_axis[3] = 0.0f;
        res.pen_depth = best_ae0.best_pen;
        res.subshape1 = 0xffffffffu;
        res.subshape2 = encode_hf_subshape(ctx, best_ae0.x, best_ae0.z, best_ae0.tri_idx);
        res.body_id2 = obs->body_id;
        res.face1_size = 0u;
        res.face2_size = 0u;
        emit_hf_hit(collector, out_tri_meta, res, obs, M_hf_to_rel, is_identity_rot, is_inside_out,
                    best_ae0.v0, best_ae0.v1, best_ae0.v2, 0u, 0u);
        ++cap_hits;
    }

    // Exact under-terrain fallback (Sphere branch ONLY; runs unconditionally even if qb.empty!).
    if (sub_type == 0u && max_under_terrain_depth > 0.0f) {
        const float p_hf_x = c_unscaled[0] / obs->scale[0];
        const float p_hf_z = c_unscaled[2] / obs->scale[2];
        const float fx = (p_hf_x - obs->origin_x) / obs->step_x;
        const float fz = (p_hf_z - obs->origin_z) / obs->step_z;
        const int32_t ix = floor_i32(fx);
        const int32_t iz = floor_i32(fz);
        const int32_t max_cell = static_cast<int32_t>(ctx.sample_count) - 2;

        if (ix >= 0 && iz >= 0 && ix <= max_cell && iz <= max_cell) {
            const uint32_t ux = static_cast<uint32_t>(ix);
            const uint32_t uz = static_cast<uint32_t>(iz);
            const uint32_t tri_idx = ((fz - static_cast<float>(iz)) < (fx - static_cast<float>(ix))) ? 1u : 0u;
            float y0 = 0.0f, y1 = 0.0f, y2 = 0.0f;
            bool ok = false;
            float v0[3], v1[3], v2[3];
            const float ox = obs->hf->offset[0];
            const float oz = obs->hf->offset[2];
            const float hsx = obs->hf->scale[0];
            const float hsz = obs->hf->scale[2];
            const float gx0 = ox + hsx * static_cast<float>(ux);
            const float gx1 = ox + hsx * static_cast<float>(ux + 1u);
            const float gz0 = oz + hsz * static_cast<float>(uz);
            const float gz1 = oz + hsz * static_cast<float>(uz + 1u);

            if (tri_idx == 0u) {
                ok = decode_hf_vertex_y(ctx, ux, uz, y0) &&
                     decode_hf_vertex_y(ctx, ux, uz + 1u, y1) &&
                     decode_hf_vertex_y(ctx, ux + 1u, uz + 1u, y2);
                v0[0] = gx0; v0[1] = y0; v0[2] = gz0;
                v1[0] = gx0; v1[1] = y1; v1[2] = gz1;
                v2[0] = gx1; v2[1] = y2; v2[2] = gz1;
            } else {
                ok = decode_hf_vertex_y(ctx, ux, uz, y0) &&
                     decode_hf_vertex_y(ctx, ux + 1u, uz + 1u, y1) &&
                     decode_hf_vertex_y(ctx, ux + 1u, uz, y2);
                v0[0] = gx0; v0[1] = y0; v0[2] = gz0;
                v1[0] = gx1; v1[1] = y1; v1[2] = gz1;
                v2[0] = gx1; v2[1] = y2; v2[2] = gz0;
            }

            if (ok) {
                const uint8_t ae = get_hf_active_edges(ctx, ux, uz, tri_idx);
                HFTriMeta meta;
                build_hf_tri_meta(meta, obs, M_hf_to_rel, is_identity_rot, is_inside_out, v0, v1, v2, ae, 1u);
                const float e0[3] = {
                    meta.v1_rel[0] - meta.v0_rel[0],
                    meta.v1_rel[1] - meta.v0_rel[1],
                    meta.v1_rel[2] - meta.v0_rel[2],
                };
                const float e1[3] = {
                    meta.v2_rel[0] - meta.v0_rel[0],
                    meta.v2_rel[1] - meta.v0_rel[1],
                    meta.v2_rel[2] - meta.v0_rel[2],
                };
                float n_rel[3];
                f3_cross(e0, e1, n_rel);
                const float n_len = sqrt_f(f3_dot(n_rel, n_rel));
                if (n_len > 1.0e-12f) {
                    const float inv_n = 1.0f / n_len;
                    n_rel[0] *= inv_n; n_rel[1] *= inv_n; n_rel[2] *= inv_n;
                    const float diff[3] = {
                        meta.v0_rel[0] - delta_pos[0],
                        meta.v0_rel[1] - delta_pos[1],
                        meta.v0_rel[2] - delta_pos[2],
                    };
                    const float depth_below = f3_dot(diff, n_rel);
                    if (depth_below > 0.0f && depth_below <= max_under_terrain_depth) {
                        res.contact1[0] = shape_pos_rel[0] - n_rel[0] * r;
                        res.contact1[1] = shape_pos_rel[1] - n_rel[1] * r;
                        res.contact1[2] = shape_pos_rel[2] - n_rel[2] * r;
                        res.contact1[3] = 0.0f;
                        res.contact2[0] = shape_pos_rel[0] + n_rel[0] * depth_below;
                        res.contact2[1] = shape_pos_rel[1] + n_rel[1] * depth_below;
                        res.contact2[2] = shape_pos_rel[2] + n_rel[2] * depth_below;
                        res.contact2[3] = 0.0f;
                        res.pen_axis[0] = -n_rel[0];
                        res.pen_axis[1] = -n_rel[1];
                        res.pen_axis[2] = -n_rel[2];
                        res.pen_axis[3] = 0.0f;
                        res.pen_depth = depth_below + r;
                        res.subshape1 = 0xffffffffu;
                        res.subshape2 = encode_hf_subshape(ctx, ux, uz, tri_idx);
                        res.body_id2 = obs->body_id;
                        res.face1_size = 0u;
                        res.face2_size = 0u;

                        const size_t prev_sz = collector->hits_size;
                        auto add_hit = reinterpret_cast<CollectorAddHitFn>(collector->vtable[6]);
                        add_hit(collector, &res);
                        const size_t new_sz = collector->hits_size;
                        if (new_sz > prev_sz && out_tri_meta != nullptr) {
                            for (size_t k = prev_sz; k < new_sz; ++k) {
                                vec_push_back(*out_tri_meta, meta);
                            }
                        }
                        __atomic_fetch_add(&dt_chain_state.hf_under_terrain_hits, 1u, __ATOMIC_RELAXED);
                    }
                }
            }
        }
    }

    collector->context = prev_context;

    if (blocks_culled > 0u) __atomic_fetch_add(&dt_chain_state.hf_range_blocks_culled, blocks_culled, __ATOMIC_RELAXED);
    if (cells_culled > 0u) __atomic_fetch_add(&dt_chain_state.hf_cells_culled, cells_culled, __ATOMIC_RELAXED);
    if (sphere_hits > 0u) __atomic_fetch_add(&dt_chain_state.hf_sphere_hits, sphere_hits, __ATOMIC_RELAXED);
    if (cap_hits > 0u) __atomic_fetch_add(&dt_chain_state.hf_capsule_hits, cap_hits, __ATOMIC_RELAXED);
    if (dead_ae0 > 0u) __atomic_fetch_add(&dt_chain_state.hf_dead_ae0_skipped, dead_ae0, __ATOMIC_RELAXED);
}

}  // extern "C"

}  // namespace dt_chain
