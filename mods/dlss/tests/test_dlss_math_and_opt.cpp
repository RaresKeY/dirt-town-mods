// Host ASan+UBSan math and optimization verification suite for mods/dlss/.
// Verifies:
//   1. Algebraic equivalence of CPU-precomputed M_reproj + M_sky vs legacy 4-matmul shader
//      across pan, orbit, translation, roll, reversed-Z & standard-Z, sky (z==0), and Halton jitter.
//   2. Rigid/skin pixel shader folded viewport scale/bias equivalence.
//   3. IEEE-754 RG16F (binary16) motion-vector quantization precision (< 0.0005 px sub-pixel,
//      exact 0.0, zero NaN/Inf across 4K motion range).
//   4. camera_cut() pure roll, pitch, yaw, translation, FOV zoom, and NaN detection.

#include "dlss-async-init.h"
#include "dlss-fxaa-skip.h"
#include "dlss-mip-bias.h"
#include "temporal-mv-queue.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>
#include <unordered_map>

namespace {

struct Vec2 {
    float x, y;
};
struct Vec2d {
    double x, y;
};
struct Vec3 {
    double x, y, z;
};
struct Vec4f {
    float x, y, z, w;
};
struct Vec4d {
    double x, y, z, w;
};
struct Mat4d {
    // Column-major: element (row r, col c) is m[4*c + r].
    double m[16]{};
    double& at(int r, int c) { return m[4 * c + r]; }
    double at(int r, int c) const { return m[4 * c + r]; }
};

struct CameraHistory {
    uint32_t width, height;
    float jitter[2];
    float current_vp[16];
    float inverse_raster_vp[16];
    float previous_vp[16];
    float current_origin[3];
    float previous_origin[3];
};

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
    uint32_t stationary;
};

Mat4d mul(const Mat4d& a, const Mat4d& b) {
    Mat4d out{};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            double s = 0.0;
            for (int k = 0; k < 4; ++k)
                s += a.at(r, k) * b.at(k, c);
            out.at(r, c) = s;
        }
    }
    return out;
}

bool invert_mat4(const Mat4d& src, Mat4d& dst) {
    double aug[4][8]{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c)
            aug[r][c] = src.at(r, c);
        aug[r][4 + r] = 1.0;
    }
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        double best = std::fabs(aug[col][col]);
        for (int r = col + 1; r < 4; ++r) {
            if (std::fabs(aug[r][col]) > best) {
                best = std::fabs(aug[r][col]);
                pivot = r;
            }
        }
        if (best < 1e-14)
            return false;
        if (pivot != col) {
            for (int c = 0; c < 8; ++c) {
                double tmp = aug[col][c];
                aug[col][c] = aug[pivot][c];
                aug[pivot][c] = tmp;
            }
        }
        const double inv_diag = 1.0 / aug[col][col];
        for (int c = 0; c < 8; ++c)
            aug[col][c] *= inv_diag;
        for (int r = 0; r < 4; ++r) {
            if (r == col)
                continue;
            const double f = aug[r][col];
            for (int c = 0; c < 8; ++c)
                aug[r][c] -= f * aug[col][c];
        }
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            dst.at(r, c) = aug[r][4 + c];
    return true;
}

Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 normalize(Vec3 v) {
    const double len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return {v.x / len, v.y / len, v.z / len};
}

// Camera-relative view matrix (rotation only; world origin is at camera position).
Mat4d make_view_rot(double yaw_deg, double pitch_deg, double roll_deg) {
    constexpr double deg2rad = 3.14159265358979323846 / 180.0;
    const double cy = std::cos(yaw_deg * deg2rad), sy = std::sin(yaw_deg * deg2rad);
    const double cp = std::cos(pitch_deg * deg2rad), sp = std::sin(pitch_deg * deg2rad);
    const double cr = std::cos(roll_deg * deg2rad), sr = std::sin(roll_deg * deg2rad);

    // Forward, right, up in right-handed world coordinates (-Z forward in view space).
    const Vec3 fwd = normalize({sy * cp, sp, -cy * cp});
    const Vec3 world_up{0.0, 1.0, 0.0};
    const Vec3 right0 = normalize(cross(fwd, world_up));
    const Vec3 up0 = cross(right0, fwd);

    const Vec3 right{right0.x * cr + up0.x * sr, right0.y * cr + up0.y * sr, right0.z * cr + up0.z * sr};
    const Vec3 up{-right0.x * sr + up0.x * cr, -right0.y * sr + up0.y * cr, -right0.z * sr + up0.z * cr};

    Mat4d v{};
    v.at(0, 0) = right.x; v.at(0, 1) = right.y; v.at(0, 2) = right.z;
    v.at(1, 0) = up.x;    v.at(1, 1) = up.y;    v.at(1, 2) = up.z;
    v.at(2, 0) = -fwd.x;  v.at(2, 1) = -fwd.y;  v.at(2, 2) = -fwd.z;
    v.at(3, 3) = 1.0;
    return v;
}

// Right-handed perspective projection, infinite far reversed-Z (near -> 1, inf -> 0) or standard-Z.
Mat4d make_proj(double fov_y_deg, double aspect, double z_near, bool reversed_z) {
    constexpr double deg2rad = 3.14159265358979323846 / 180.0;
    const double f = 1.0 / std::tan(0.5 * fov_y_deg * deg2rad);
    Mat4d p{};
    p.at(0, 0) = f / aspect;
    p.at(1, 1) = f;
    p.at(3, 2) = -1.0;
    if (reversed_z) {
        p.at(2, 2) = 0.0;
        p.at(2, 3) = z_near;
    } else {
        const double z_far = 5000.0;
        p.at(2, 2) = z_far / (z_near - z_far);
        p.at(2, 3) = (z_far * z_near) / (z_near - z_far);
    }
    return p;
}

// Apply Halton jitter exactly as jitter-view.S does: P_jit = J * P_curr.
Mat4d apply_jitter(const Mat4d& vp, float jx, float jy, uint32_t w, uint32_t h) {
    const double jcx = 2.0 * static_cast<double>(jx) / static_cast<double>(w);
    const double jcy = -2.0 * static_cast<double>(jy) / static_cast<double>(h);
    Mat4d out = vp;
    for (int c = 0; c < 4; ++c) {
        out.at(0, c) += jcx * vp.at(3, c);
        out.at(1, c) += jcy * vp.at(3, c);
    }
    return out;
}

void store_mat4f(float dst[16], const Mat4d& src) {
    for (int i = 0; i < 16; ++i)
        dst[i] = static_cast<float>(src.m[i]);
}

// ---- Exact mirror of production motion-pass.cpp functions ----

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

    const double q30 = mat(frame.inverse_raster_vp, 3, 0);
    const double q31 = mat(frame.inverse_raster_vp, 3, 1);
    const double q32 = mat(frame.inverse_raster_vp, 3, 2);
    const double q33 = mat(frame.inverse_raster_vp, 3, 3);
    const double w0 = 0.5 * q32 + q33;
    const double w1 = 0.25 * q32 + q33;
    if (std::fabs(q30) <= 1e-7 && std::fabs(q31) <= 1e-7
        && std::fabs(w0) > 1e-7 && std::fabs(w1) > 1e-7) {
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
        if (std::fabs(current_w) > 1e-6) {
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

// ---- Double-precision evaluation of collapsed M_reproj + M_sky (proves exact algebraic identity) ----

Vec2d new_camera_motion_double(const Mat4d& vp_prev, const Mat4d& vp_curr, const Mat4d& inv_vp_jit,
                               const double delta[3], float jx, float jy, uint32_t W, uint32_t H,
                               uint32_t px, uint32_t py, double z, double clear_depth) {
    const double uvx = (double(px) + 0.5) / double(W);
    const double uvy = (double(py) + 0.5) / double(H);
    const double clipX = uvx * 2.0 - 1.0;
    const double clipY = uvy * -2.0 + 1.0;
    const double jcx = 2.0 * double(jx) / double(W);
    const double jcy = -2.0 * double(jy) / double(H);
    const double curX = clipX - jcx;
    const double curY = clipY - jcy;
    const double halfW = 0.5 * double(W);
    const double halfH = -0.5 * double(H);

    constexpr int rows[3] = {0, 1, 3};
    if (z == clear_depth) {
        const double q30 = inv_vp_jit.at(3, 0);
        const double q31 = inv_vp_jit.at(3, 1);
        const double q32 = inv_vp_jit.at(3, 2);
        const double q33 = inv_vp_jit.at(3, 3);
        const double w0 = 0.5 * q32 + q33;
        const double w1 = 0.25 * q32 + q33;
        if (!(std::fabs(q30) <= 1e-7 && std::fabs(q31) <= 1e-7
              && std::fabs(w0) > 1e-7 && std::fabs(w1) > 1e-7))
            return {0.0, 0.0};
        const double alpha = 1.0 / w1 - 1.0 / w0;
        const double beta = 0.25 / w1 - 0.5 / w0;
        double d[3][3];
        for (int k = 0; k < 3; ++k) {
            d[k][0] = alpha * inv_vp_jit.at(k, 0);
            d[k][1] = alpha * inv_vp_jit.at(k, 1);
            d[k][2] = beta * inv_vp_jit.at(k, 2) + alpha * inv_vp_jit.at(k, 3);
        }
        const double current_w = vp_curr.at(3, 0) * d[0][2]
                               + vp_curr.at(3, 1) * d[1][2]
                               + vp_curr.at(3, 2) * d[2][2];
        if (std::fabs(current_w) <= 1e-6)
            return {0.0, 0.0};
        const double sign = current_w < 0.0 ? -1.0 : 1.0;
        double sky[3][3];
        for (int ri = 0; ri < 3; ++ri) {
            const int r = rows[ri];
            for (int c = 0; c < 3; ++c)
                sky[ri][c] = sign * (vp_prev.at(r, 0) * d[0][c]
                                   + vp_prev.at(r, 1) * d[1][c]
                                   + vp_prev.at(r, 2) * d[2][c]);
        }
        const double prevW = sky[2][0] * clipX + sky[2][1] * clipY + sky[2][2];
        if (!(prevW > 1e-6))
            return {0.0, 0.0};
        const double prevX = sky[0][0] * clipX + sky[0][1] * clipY + sky[0][2];
        const double prevY = sky[1][0] * clipX + sky[1][1] * clipY + sky[1][2];
        return {(prevX / prevW - curX) * halfW, (prevY / prevW - curY) * halfH};
    }

    double reproj[3][4];
    for (int ri = 0; ri < 3; ++ri) {
        const int r = rows[ri];
        const double a0 = vp_prev.at(r, 0);
        const double a1 = vp_prev.at(r, 1);
        const double a2 = vp_prev.at(r, 2);
        const double a3 = a0 * delta[0] + a1 * delta[1] + a2 * delta[2] + vp_prev.at(r, 3);
        for (int c = 0; c < 4; ++c)
            reproj[ri][c] = a0 * inv_vp_jit.at(0, c) + a1 * inv_vp_jit.at(1, c)
                          + a2 * inv_vp_jit.at(2, c) + a3 * inv_vp_jit.at(3, c);
    }
    const double prevW = reproj[2][0] * clipX + reproj[2][1] * clipY + reproj[2][2] * z + reproj[2][3];
    if (!(prevW > 0.0))
        return {0.0, 0.0};
    const double prevX = reproj[0][0] * clipX + reproj[0][1] * clipY + reproj[0][2] * z + reproj[0][3];
    const double prevY = reproj[1][0] * clipX + reproj[1][1] * clipY + reproj[1][2] * z + reproj[1][3];
    return {(prevX / prevW - curX) * halfW, (prevY / prevW - curY) * halfH};
}

Vec4d mul_mat4d(const Mat4d& m, Vec4d v) {
    return {
        m.at(0, 0) * v.x + m.at(0, 1) * v.y + m.at(0, 2) * v.z + m.at(0, 3) * v.w,
        m.at(1, 0) * v.x + m.at(1, 1) * v.y + m.at(1, 2) * v.z + m.at(1, 3) * v.w,
        m.at(2, 0) * v.x + m.at(2, 1) * v.y + m.at(2, 2) * v.z + m.at(2, 3) * v.w,
        m.at(3, 0) * v.x + m.at(3, 1) * v.y + m.at(3, 2) * v.z + m.at(3, 3) * v.w,
    };
}

Vec2d legacy_camera_motion_double(const Mat4d& vp_prev, const Mat4d& vp_curr, const Mat4d& inv_vp_jit,
                                  const double delta[3], uint32_t W, uint32_t H,
                                  uint32_t px, uint32_t py, double z, double clear_depth) {
    const double uvx = (double(px) + 0.5) / double(W);
    const double uvy = (double(py) + 0.5) / double(H);
    const double clipX = uvx * 2.0 - 1.0;
    const double clipY = uvy * -2.0 + 1.0;

    if (z == clear_depth) {
        const Vec4d p0 = mul_mat4d(inv_vp_jit, {clipX, clipY, 0.5, 1.0});
        const Vec4d p1 = mul_mat4d(inv_vp_jit, {clipX, clipY, 0.25, 1.0});
        if (std::fabs(p0.w) <= 1e-7 || std::fabs(p1.w) <= 1e-7)
            return {0.0, 0.0};
        Vec4d dir{p1.x / p1.w - p0.x / p0.w, p1.y / p1.w - p0.y / p0.w, p1.z / p1.w - p0.z / p0.w, 0.0};
        Vec4d current = mul_mat4d(vp_curr, dir);
        if (current.w < 0.0) {
            dir = {-dir.x, -dir.y, -dir.z, 0.0};
            current = {-current.x, -current.y, -current.z, -current.w};
        }
        const Vec4d previous = mul_mat4d(vp_prev, dir);
        if (!(current.w > 1e-6 && previous.w > 1e-6))
            return {0.0, 0.0};
        return {(previous.x / previous.w - current.x / current.w) * 0.5 * double(W),
                (previous.y / previous.w - current.y / current.w) * -0.5 * double(H)};
    }

    Vec4d world = mul_mat4d(inv_vp_jit, {clipX, clipY, z, 1.0});
    const Vec4d current = mul_mat4d(vp_curr, world);
    world.x += delta[0] * world.w;
    world.y += delta[1] * world.w;
    world.z += delta[2] * world.w;
    const Vec4d previous = mul_mat4d(vp_prev, world);
    if (!(current.w > 0.0 && previous.w > 0.0))
        return {0.0, 0.0};
    return {(previous.x / previous.w - current.x / current.w) * 0.5 * double(W),
            (previous.y / previous.w - current.y / current.w) * -0.5 * double(H)};
}

// ---- Exact double-precision reference of the original 4-matmul shader ----

Vec4d mul_mat4f_as_d(const float m[16], Vec4d v) {
    return {
        double(m[0]) * v.x + double(m[4]) * v.y + double(m[8]) * v.z + double(m[12]) * v.w,
        double(m[1]) * v.x + double(m[5]) * v.y + double(m[9]) * v.z + double(m[13]) * v.w,
        double(m[2]) * v.x + double(m[6]) * v.y + double(m[10]) * v.z + double(m[14]) * v.w,
        double(m[3]) * v.x + double(m[7]) * v.y + double(m[11]) * v.z + double(m[15]) * v.w,
    };
}

Vec2d exact_double_motion(const CameraHistory& frame, const float delta[3], uint32_t px, uint32_t py,
                          float z, float clear_depth) {
    const double uvx = (double(px) + 0.5) / double(frame.width);
    const double uvy = (double(py) + 0.5) / double(frame.height);
    const double clipX = uvx * 2.0 - 1.0;
    const double clipY = uvy * -2.0 + 1.0;

    if (z == clear_depth) {
        const Vec4d p0 = mul_mat4f_as_d(frame.inverse_raster_vp, {clipX, clipY, 0.5, 1.0});
        const Vec4d p1 = mul_mat4f_as_d(frame.inverse_raster_vp, {clipX, clipY, 0.25, 1.0});
        if (std::fabs(p0.w) <= 1e-7 || std::fabs(p1.w) <= 1e-7)
            return {0.0, 0.0};
        Vec4d dir{p1.x / p1.w - p0.x / p0.w, p1.y / p1.w - p0.y / p0.w, p1.z / p1.w - p0.z / p0.w, 0.0};
        Vec4d current = mul_mat4f_as_d(frame.current_vp, dir);
        if (current.w < 0.0) {
            dir = {-dir.x, -dir.y, -dir.z, 0.0};
            current = {-current.x, -current.y, -current.z, -current.w};
        }
        const Vec4d previous = mul_mat4f_as_d(frame.previous_vp, dir);
        if (!(current.w > 1e-6 && previous.w > 1e-6))
            return {0.0, 0.0};
        return {(previous.x / previous.w - current.x / current.w) * 0.5 * double(frame.width),
                (previous.y / previous.w - current.y / current.w) * -0.5 * double(frame.height)};
    }

    Vec4d world = mul_mat4f_as_d(frame.inverse_raster_vp, {clipX, clipY, double(z), 1.0});
    const Vec4d current = mul_mat4f_as_d(frame.current_vp, world);
    world.x += double(delta[0]) * world.w;
    world.y += double(delta[1]) * world.w;
    world.z += double(delta[2]) * world.w;
    const Vec4d previous = mul_mat4f_as_d(frame.previous_vp, world);
    if (!(current.w > 0.0 && previous.w > 0.0))
        return {0.0, 0.0};
    return {(previous.x / previous.w - current.x / current.w) * 0.5 * double(frame.width),
            (previous.y / previous.w - current.y / current.w) * -0.5 * double(frame.height)};
}

// ---- Legacy 4-matmul shader reference (float32, exact port of original camera-motion.hlsli) ----

Vec4f mul_mat4f_vec4f(const float m[16], Vec4f v) {
    return {
        m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12] * v.w,
        m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13] * v.w,
        m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14] * v.w,
        m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15] * v.w,
    };
}

Vec2 legacy_camera_motion(const CameraHistory& frame, const float delta[3], uint32_t px, uint32_t py,
                          float z, float clear_depth, bool reset, bool stationary) {
    if (reset || stationary || !(z >= 0.0f && z <= 1.0f))
        return {0.0f, 0.0f};

    const float uvx = (static_cast<float>(px) + 0.5f) / static_cast<float>(frame.width);
    const float uvy = (static_cast<float>(py) + 0.5f) / static_cast<float>(frame.height);
    const float clipX = uvx * 2.0f - 1.0f;
    const float clipY = uvy * -2.0f + 1.0f;

    if (z == clear_depth) {
        const Vec4f p0 = mul_mat4f_vec4f(frame.inverse_raster_vp, {clipX, clipY, 0.5f, 1.0f});
        const Vec4f p1 = mul_mat4f_vec4f(frame.inverse_raster_vp, {clipX, clipY, 0.25f, 1.0f});
        if (std::fabs(p0.w) <= 1e-7f || std::fabs(p1.w) <= 1e-7f)
            return {0.0f, 0.0f};
        Vec4f dir{
            p1.x / p1.w - p0.x / p0.w,
            p1.y / p1.w - p0.y / p0.w,
            p1.z / p1.w - p0.z / p0.w,
            0.0f,
        };
        Vec4f current = mul_mat4f_vec4f(frame.current_vp, dir);
        if (current.w < 0.0f) {
            dir = {-dir.x, -dir.y, -dir.z, 0.0f};
            current = {-current.x, -current.y, -current.z, -current.w};
        }
        const Vec4f previous = mul_mat4f_vec4f(frame.previous_vp, dir);
        if (!(current.w > 1e-6f && previous.w > 1e-6f))
            return {0.0f, 0.0f};
        const float dx = previous.x / previous.w - current.x / current.w;
        const float dy = previous.y / previous.w - current.y / current.w;
        return {dx * 0.5f * static_cast<float>(frame.width),
                dy * -0.5f * static_cast<float>(frame.height)};
    }

    Vec4f world = mul_mat4f_vec4f(frame.inverse_raster_vp, {clipX, clipY, z, 1.0f});
    const Vec4f current = mul_mat4f_vec4f(frame.current_vp, world);
    world.x += delta[0] * world.w;
    world.y += delta[1] * world.w;
    world.z += delta[2] * world.w;
    const Vec4f previous = mul_mat4f_vec4f(frame.previous_vp, world);
    if (!(current.w > 0.0f && previous.w > 0.0f))
        return {0.0f, 0.0f};
    const float dx = previous.x / previous.w - current.x / current.w;
    const float dy = previous.y / previous.w - current.y / current.w;
    return {dx * 0.5f * static_cast<float>(frame.width),
            dy * -0.5f * static_cast<float>(frame.height)};
}

// ---- New collapsed shader (exact port of new camera-motion.hlsli) ----

Vec2 new_camera_motion(const CameraConstants& c, uint32_t px, uint32_t py, float z) {
    if (c.reset != 0u || c.stationary != 0u || !(z >= 0.0f && z <= 1.0f))
        return {0.0f, 0.0f};

    const float uvx = (static_cast<float>(px) + 0.5f) * c.inv_render_size[0];
    const float uvy = (static_cast<float>(py) + 0.5f) * c.inv_render_size[1];
    const float clipX = uvx * 2.0f - 1.0f;
    const float clipY = uvy * -2.0f + 1.0f;
    const float curX = clipX - c.jitter_clip[0];
    const float curY = clipY - c.jitter_clip[1];

    if (z == c.clear_depth) {
        const float prevW = c.sky_row3[0] * clipX + c.sky_row3[1] * clipY + c.sky_row3[2];
        if (!(prevW > 1e-6f))
            return {0.0f, 0.0f};
        const float prevX = c.sky_row0[0] * clipX + c.sky_row0[1] * clipY + c.sky_row0[2];
        const float prevY = c.sky_row1[0] * clipX + c.sky_row1[1] * clipY + c.sky_row1[2];
        const float rcpW = 1.0f / prevW;
        return {(prevX * rcpW - curX) * c.half_render_size[0],
                (prevY * rcpW - curY) * c.half_render_size[1]};
    }

    const float prevW = c.reproj_row3[0] * clipX + c.reproj_row3[1] * clipY
                      + c.reproj_row3[2] * z + c.reproj_row3[3];
    if (!(prevW > 0.0f))
        return {0.0f, 0.0f};
    const float prevX = c.reproj_row0[0] * clipX + c.reproj_row0[1] * clipY
                      + c.reproj_row0[2] * z + c.reproj_row0[3];
    const float prevY = c.reproj_row1[0] * clipX + c.reproj_row1[1] * clipY
                      + c.reproj_row1[2] * z + c.reproj_row1[3];
    const float rcpW = 1.0f / prevW;
    return {(prevX * rcpW - curX) * c.half_render_size[0],
            (prevY * rcpW - curY) * c.half_render_size[1]};
}

// ---- Exact IEEE-754 float32 <-> float16 (round-to-nearest-even) ----

uint16_t float_to_f16(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    int32_t exp = static_cast<int32_t>((bits >> 23) & 0xffu) - 127 + 15;
    uint32_t mant = bits & 0x7fffffu;

    if (((bits >> 23) & 0xffu) == 0xffu) {
        // Inf or NaN
        return static_cast<uint16_t>(sign | 0x7c00u | (mant ? 0x0200u : 0u));
    }
    if (exp <= 0) {
        if (exp < -10)
            return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        const int shift = 14 - exp;
        const uint32_t half_bit = 1u << (shift - 1);
        const uint32_t remainder = mant & ((1u << shift) - 1u);
        uint32_t rounded = mant >> shift;
        if (remainder > half_bit || (remainder == half_bit && (rounded & 1u)))
            ++rounded;
        return static_cast<uint16_t>(sign | rounded);
    }
    if (exp >= 31)
        return static_cast<uint16_t>(sign | 0x7c00u);

    const uint32_t remainder = mant & 0x1fffu;
    uint32_t rounded = mant >> 13;
    if (remainder > 0x1000u || (remainder == 0x1000u && (rounded & 1u))) {
        ++rounded;
        if (rounded == 0x400u) {
            rounded = 0;
            ++exp;
            if (exp >= 31)
                return static_cast<uint16_t>(sign | 0x7c00u);
        }
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | rounded);
}

float f16_to_float(uint16_t h) {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    const uint32_t exp = (h >> 10) & 0x1fu;
    uint32_t mant = h & 0x3ffu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            int32_t e = -14;
            while ((mant & 0x400u) == 0) {
                mant <<= 1;
                --e;
            }
            mant &= 0x3ffu;
            bits = sign | (static_cast<uint32_t>(e + 127) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7f800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

int failures = 0;

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++failures;
    }
}

void test_camera_motion_equivalence() {
    struct Scenario {
        const char* name;
        double yaw0, pitch0, roll0;
        double yaw1, pitch1, roll1;
        double dx, dy, dz;
        bool reversed_z;
    };
    const Scenario scenarios[] = {
        {"pan_yaw_pitch_revz",     15.0,  5.0,  0.0,  16.0,  5.4,  0.0,  0.0,   0.0,  0.0,  true},
        {"orbit_revz",            -40.0, 20.0,  2.0, -39.2, 19.6,  2.3,  0.35, -0.1,  0.25, true},
        {"pure_translation_revz",  90.0, -8.0,  0.0,  90.0, -8.0,  0.0, -0.5,   0.1,  0.4,  true},
        {"pure_roll_revz",          0.0,  0.0,  5.0,   0.0,  0.0,  7.0,  0.0,   0.0,  0.0,  true},
        {"standard_z_orbit",       30.0, 10.0,  0.0,  31.2, 10.5,  0.5,  0.3,   0.1, -0.2,  false},
    };
    const float halton[][2] = {
        { 0.0f,         -0.16666667f},
        {-0.25f,         0.16666667f},
        { 0.25f,        -0.38888889f},
        {-0.375f,       -0.05555556f},
        { 0.4375f,       0.38888889f},
    };
    const float revz_depths[] = {0.5f, 0.1f, 0.02f, 0.005f, 0.001f, 0.0001f};
    const float stdz_depths[] = {0.001f, 0.1f, 0.5f, 0.9f, 0.99f, 0.999f};

    constexpr uint32_t W = 1920, H = 1080;
    const double aspect = static_cast<double>(W) / static_cast<double>(H);
    const uint32_t sample_x[] = {0, 127, 480, 960, 1440, 1919};
    const uint32_t sample_y[] = {0, 113, 270, 540, 810, 1079};

    double max_alg_scene_err = 0.0;
    double max_alg_sky_err = 0.0;
    double max_f32_scene_err = 0.0;
    double max_f32_sky_err = 0.0;
    double max_legacy_scene_err = 0.0;

    for (const auto& sc : scenarios) {
        const Mat4d proj = make_proj(65.0, aspect, 0.1, sc.reversed_z);
        const Mat4d vp_prev = mul(proj, make_view_rot(sc.yaw0, sc.pitch0, sc.roll0));
        const Mat4d vp_curr = mul(proj, make_view_rot(sc.yaw1, sc.pitch1, sc.roll1));
        const float clear_depth = sc.reversed_z ? 0.0f : 1.0f;
        const float* depths = sc.reversed_z ? revz_depths : stdz_depths;
        const double delta_d[3] = {sc.dx, sc.dy, sc.dz};

        for (const auto& jit : halton) {
            const Mat4d vp_jit = apply_jitter(vp_curr, jit[0], jit[1], W, H);
            Mat4d inv_vp_jit{};
            expect(invert_mat4(vp_jit, inv_vp_jit), "invert_mat4 succeeded");

            CameraHistory frame{};
            frame.width = W;
            frame.height = H;
            frame.jitter[0] = jit[0];
            frame.jitter[1] = jit[1];
            store_mat4f(frame.current_vp, vp_curr);
            store_mat4f(frame.previous_vp, vp_prev);
            store_mat4f(frame.inverse_raster_vp, inv_vp_jit);
            const float delta[3] = {static_cast<float>(sc.dx), static_cast<float>(sc.dy), static_cast<float>(sc.dz)};

            CameraConstants c{};
            c.width = W;
            c.height = H;
            c.jitter_clip[0] = static_cast<float>(2.0 * static_cast<double>(jit[0]) / static_cast<double>(W));
            c.jitter_clip[1] = static_cast<float>(-2.0 * static_cast<double>(jit[1]) / static_cast<double>(H));
            c.inv_render_size[0] = static_cast<float>(1.0 / static_cast<double>(W));
            c.inv_render_size[1] = static_cast<float>(1.0 / static_cast<double>(H));
            c.half_render_size[0] = static_cast<float>(0.5 * static_cast<double>(W));
            c.half_render_size[1] = static_cast<float>(-0.5 * static_cast<double>(H));
            c.clear_depth = clear_depth;
            precompute_camera_matrices(c, frame, delta);

            for (uint32_t py : sample_y) {
                for (uint32_t px : sample_x) {
                    // Scene depths
                    for (int di = 0; di < 6; ++di) {
                        // 1. Exact algebraic identity (double precision, both reversed-Z and standard-Z)
                        const Vec2d alg_ref = legacy_camera_motion_double(vp_prev, vp_curr, inv_vp_jit, delta_d,
                                                                          W, H, px, py, depths[di], clear_depth);
                        const Vec2d alg_opt = new_camera_motion_double(vp_prev, vp_curr, inv_vp_jit, delta_d,
                                                                       jit[0], jit[1], W, H, px, py, depths[di], clear_depth);
                        const double ae = std::fmax(std::fabs(alg_opt.x - alg_ref.x),
                                                    std::fabs(alg_opt.y - alg_ref.y));
                        if (ae > max_alg_scene_err) max_alg_scene_err = ae;

                        // 2. Float32 GPU shader precision on Dirt Town's reversed-Z path
                        if (sc.reversed_z) {
                            const Vec2d exact = exact_double_motion(frame, delta, px, py, depths[di], clear_depth);
                            const Vec2 ref = legacy_camera_motion(frame, delta, px, py, depths[di], clear_depth, false, false);
                            const Vec2 opt = new_camera_motion(c, px, py, depths[di]);
                            const double oe = std::fmax(std::fabs(double(opt.x) - exact.x),
                                                        std::fabs(double(opt.y) - exact.y));
                            const double le = std::fmax(std::fabs(double(ref.x) - exact.x),
                                                        std::fabs(double(ref.y) - exact.y));
                            if (oe > max_f32_scene_err) max_f32_scene_err = oe;
                            if (le > max_legacy_scene_err) max_legacy_scene_err = le;
                        }
                    }
                    // Sky depth (z == clear_depth)
                    const Vec2d alg_sky_ref = legacy_camera_motion_double(vp_prev, vp_curr, inv_vp_jit, delta_d,
                                                                          W, H, px, py, clear_depth, clear_depth);
                    const Vec2d alg_sky_opt = new_camera_motion_double(vp_prev, vp_curr, inv_vp_jit, delta_d,
                                                                       jit[0], jit[1], W, H, px, py, clear_depth, clear_depth);
                    const double ase = std::fmax(std::fabs(alg_sky_opt.x - alg_sky_ref.x),
                                                 std::fabs(alg_sky_opt.y - alg_sky_ref.y));
                    if (ase > max_alg_sky_err) max_alg_sky_err = ase;

                    if (sc.reversed_z) {
                        const Vec2d exact_sky = exact_double_motion(frame, delta, px, py, clear_depth, clear_depth);
                        const Vec2 opt_sky = new_camera_motion(c, px, py, clear_depth);
                        const double ose = std::fmax(std::fabs(double(opt_sky.x) - exact_sky.x),
                                                     std::fabs(double(opt_sky.y) - exact_sky.y));
                        if (ose > max_f32_sky_err) max_f32_sky_err = ose;
                    }
                }
            }
        }
    }

    std::printf("Algebraic identity (double): max_scene_err=%.3e px, max_sky_err=%.3e px\n"
                "Reversed-Z float32 GPU path: new_scene_err=%.3e px (legacy=%.3e px), new_sky_err=%.3e px\n",
                max_alg_scene_err, max_alg_sky_err,
                max_f32_scene_err, max_legacy_scene_err, max_f32_sky_err);
    expect(max_alg_scene_err < 1e-9, "algebraic identity scene error < 1e-9 px");
    expect(max_alg_sky_err < 1e-9, "algebraic identity sky error < 1e-9 px");
    expect(max_f32_scene_err < 5e-4, "float32 reversed-Z scene motion error < 5e-4 px");
    expect(max_f32_sky_err < 1e-3, "float32 reversed-Z sky motion error < 1e-3 px");
    expect(max_f32_scene_err < max_legacy_scene_err, "new shader is strictly more accurate than legacy");

    // Verify stationary and reset early-out produce exact 0.0
    CameraConstants stationary_c{};
    stationary_c.width = W;
    stationary_c.height = H;
    stationary_c.stationary = 1u;
    const Vec2 s_out = new_camera_motion(stationary_c, 500, 500, 0.5f);
    expect(s_out.x == 0.0f && s_out.y == 0.0f, "stationary camera emits exact (0,0)");
    stationary_c.stationary = 0u;
    stationary_c.reset = 1u;
    const Vec2 r_out = new_camera_motion(stationary_c, 500, 500, 0.5f);
    expect(r_out.x == 0.0f && r_out.y == 0.0f, "reset history emits exact (0,0)");
}

void test_viewport_fold_equivalence() {
    constexpr float W = 3840.0f, H = 2160.0f;
    const float djx = 0.375f, djy = -0.2777778f;
    const float sx = 0.5f * W, sy = -0.5f * H;
    const float bx = 0.5f * W + djx, by = 0.5f * H + djy;
    double max_err = 0.0;
    for (int i = -10; i <= 10; ++i) {
        const float ndc_x = 0.09f * static_cast<float>(i);
        const float ndc_y = -0.08f * static_cast<float>(i);
        const float pos_x = 1234.5f + static_cast<float>(i) * 17.0f;
        const float pos_y = 987.5f - static_cast<float>(i) * 13.0f;
        const float ref_x = (ndc_x * 0.5f + 0.5f) * W - pos_x + djx;
        const float ref_y = (ndc_y * -0.5f + 0.5f) * H - pos_y + djy;
        const float opt_x = std::fmaf(ndc_x, sx, bx) - pos_x;
        const float opt_y = std::fmaf(ndc_y, sy, by) - pos_y;
        const double ex = std::fabs(static_cast<double>(opt_x) - static_cast<double>(ref_x));
        const double ey = std::fabs(static_cast<double>(opt_y) - static_cast<double>(ref_y));
        if (ex > max_err) max_err = ex;
        if (ey > max_err) max_err = ey;
    }
    std::printf("Viewport fold equivalence: max_err=%.3e px\n", max_err);
    expect(max_err < 1e-3, "viewport fold equivalence < 1e-3 px");
}

void test_rg16f_precision() {
    // Exact zero
    const uint16_t h0 = float_to_f16(0.0f);
    expect(h0 == 0x0000u && f16_to_float(h0) == 0.0f, "RG16F exact 0.0");

    // Sub-pixel range [-1.0, +1.0]: max quantization error must be < 0.0005 px
    double max_subpixel_err = 0.0;
    for (int i = -10000; i <= 10000; ++i) {
        const float v = static_cast<float>(i) * 0.0001f;
        const float q = f16_to_float(float_to_f16(v));
        expect(std::isfinite(q), "RG16F sub-pixel value finite");
        const double err = std::fabs(static_cast<double>(q) - static_cast<double>(v));
        if (err > max_subpixel_err)
            max_subpixel_err = err;
    }
    std::printf("RG16F sub-pixel [-1,+1] max_err=%.6f px\n", max_subpixel_err);
    expect(max_subpixel_err < 0.0005, "RG16F sub-pixel max_err < 0.0005 px");

    // Full 4K motion range [-3840, +3840]: no NaN or Inf
    bool all_finite = true;
    for (int i = -3840; i <= 3840; i += 7) {
        const float v = static_cast<float>(i) + 0.375f;
        const float q = f16_to_float(float_to_f16(v));
        if (!std::isfinite(q))
            all_finite = false;
    }
    expect(all_finite, "RG16F 4K motion range has no NaN/Inf");
}

void test_camera_cut_roll() {
    const Mat4d proj = make_proj(65.0, 16.0 / 9.0, 0.1, true);
    const Mat4d vp0 = mul(proj, make_view_rot(20.0, 10.0, 0.0));
    const float zero_delta[3] = {0.0f, 0.0f, 0.0f};

    auto eval_cut = [&](const Mat4d& vp1, const float delta[3]) -> bool {
        CameraHistory h{};
        store_mat4f(h.previous_vp, vp0);
        store_mat4f(h.current_vp, vp1);
        return camera_cut(h, delta);
    };

    // Pure roll tests
    expect(!eval_cut(mul(proj, make_view_rot(20.0, 10.0, 0.0)), zero_delta), "roll 0 deg -> no cut");
    expect(!eval_cut(mul(proj, make_view_rot(20.0, 10.0, 30.0)), zero_delta), "roll 30 deg -> no cut");
    expect(!eval_cut(mul(proj, make_view_rot(20.0, 10.0, 44.9)), zero_delta), "roll 44.9 deg -> no cut");
    expect(eval_cut(mul(proj, make_view_rot(20.0, 10.0, 45.1)), zero_delta), "roll 45.1 deg -> cut");
    expect(eval_cut(mul(proj, make_view_rot(20.0, 10.0, -60.0)), zero_delta), "roll -60 deg -> cut");
    expect(eval_cut(mul(proj, make_view_rot(20.0, 10.0, 90.0)), zero_delta), "roll 90 deg -> cut");
    expect(eval_cut(mul(proj, make_view_rot(20.0, 10.0, 180.0)), zero_delta), "roll 180 deg -> cut");

    // Pitch & yaw tests
    expect(!eval_cut(mul(proj, make_view_rot(64.0, 10.0, 0.0)), zero_delta), "yaw 44 deg -> no cut");
    expect(eval_cut(mul(proj, make_view_rot(66.0, 10.0, 0.0)), zero_delta), "yaw 46 deg -> cut");
    expect(!eval_cut(mul(proj, make_view_rot(20.0, 54.0, 0.0)), zero_delta), "pitch 44 deg -> no cut");
    expect(eval_cut(mul(proj, make_view_rot(20.0, 56.0, 0.0)), zero_delta), "pitch 46 deg -> cut");

    // Translation tests
    const float d_ok[3] = {7.9f, 0.0f, 0.0f};
    const float d_cut[3] = {8.1f, 0.0f, 0.0f};
    expect(!eval_cut(vp0, d_ok), "translation 7.9m -> no cut");
    expect(eval_cut(vp0, d_cut), "translation 8.1m -> cut");

    // Smooth FOV zoom without rotation -> no cut
    const Mat4d proj_zoom = make_proj(45.0, 16.0 / 9.0, 0.1, true);
    expect(!eval_cut(mul(proj_zoom, make_view_rot(20.0, 10.0, 0.0)), zero_delta), "FOV zoom -> no cut");

    // NaN safety -> must trigger cut
    CameraHistory nan_h{};
    store_mat4f(nan_h.previous_vp, vp0);
    store_mat4f(nan_h.current_vp, vp0);
    nan_h.current_vp[0] = std::numeric_limits<float>::quiet_NaN();
    expect(camera_cut(nan_h, zero_delta), "NaN matrix -> cut");

    std::printf("camera_cut() roll/pitch/yaw/translation/zoom/NaN checks passed.\n");
}

void test_dlss_mip_lod_bias_math_and_filter() {
    // 1. freestanding_log2f accuracy vs std::log2f (<= 1 ULP) across wide range + subnormals + presets
    double max_preset_err = 0.0;
    double max_rel_err = 0.0;
    const float samples[] = {
        1.0f / 1024.0f, 0.1f, 0.25f, 1.0f / 3.0f, 0.5f, 0.58f, 2.0f / 3.0f,
        0.75f, 0.999f, 1.0f, 1.001f, 1.41421356f, 1.5f, 2.0f, 3.14159265f, 16.0f,
        1e-39f, // subnormal
    };
    for (float x : samples) {
        const float got = dt_dlss::freestanding_log2f(x);
        const double ref = std::log2(static_cast<double>(x));
        const double err = std::fabs(static_cast<double>(got) - ref);
        const double scale = std::fmax(1.0, std::fabs(ref));
        if (err / scale > max_rel_err)
            max_rel_err = err / scale;
        if (x >= 0.1f && x <= 4.0f && err > max_preset_err)
            max_preset_err = err;
    }
    for (int i = 1; i <= 400; ++i) {
        const float x = static_cast<float>(i) * 0.01f;
        const float got = dt_dlss::freestanding_log2f(x);
        const double ref = std::log2(static_cast<double>(x));
        const double err = std::fabs(static_cast<double>(got) - ref);
        const double scale = std::fmax(1.0, std::fabs(ref));
        if (err / scale > max_rel_err)
            max_rel_err = err / scale;
        if (x >= 0.1f && x <= 4.0f && err > max_preset_err)
            max_preset_err = err;
    }
    std::printf("freestanding_log2f max_preset_err=%.9f max_rel_err=%.9e\n", max_preset_err, max_rel_err);
    expect(max_preset_err < 1e-6, "freestanding_log2f matches std::log2 within 1e-6 on [0.1, 4.0]");
    expect(max_rel_err < 1e-6, "freestanding_log2f relative error < 1e-6 across all normals & subnormals");
    expect(dt_dlss::freestanding_log2f(0.0f) == 0.0f, "log2f(0) safe guard");
    expect(dt_dlss::freestanding_log2f(-1.0f) == 0.0f, "log2f(-1) safe guard");
    expect(dt_dlss::freestanding_log2f(std::numeric_limits<float>::quiet_NaN()) == 0.0f, "log2f(NaN) safe guard");
    expect(dt_dlss::freestanding_log2f(std::numeric_limits<float>::infinity()) == 0.0f, "log2f(Inf) safe guard");

    // 2. Standard NVIDIA DLSS mip LOD bias formula: clamp(log2(rw / dw) - 1.0, -3.0, 0.0)
    auto near_f = [](float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; };
    expect(dt_dlss::compute_dlss_mip_lod_bias(1920, 1920, false) == 0.0f, "DLSS Off/Native reverts to exact 0.0");
    expect(dt_dlss::compute_dlss_mip_lod_bias(960, 1920, false) == 0.0f, "DLSS Off at 50% reverts to exact 0.0");
    expect(dt_dlss::compute_dlss_mip_lod_bias(0, 1920, true) == 0.0f, "zero render width -> 0.0");
    expect(dt_dlss::compute_dlss_mip_lod_bias(1920, 0, true) == 0.0f, "zero display width -> 0.0");
    expect(dt_dlss::compute_dlss_mip_lod_bias(1920, 1920, true) == 0.0f, "DLAA 100% -> 0.0 (no over-bias)");
    expect(near_f(dt_dlss::compute_dlss_mip_lod_bias(1440, 1920, true), 0.5f * std::log2f(0.75f)), "Ultra Quality 75% Balanced");
    expect(near_f(dt_dlss::compute_dlss_mip_lod_bias(1280, 1920, true), 0.5f * std::log2f(2.0f / 3.0f)), "Quality 66.7% Balanced");
    expect(near_f(dt_dlss::compute_dlss_mip_lod_bias(1114, 1920, true), 0.5f * std::log2f(1114.0f / 1920.0f)), "Balanced 58% Balanced");
    expect(near_f(dt_dlss::compute_dlss_mip_lod_bias(960, 1920, true), -0.5f), "Performance 50% Balanced -> -0.5");
    expect(near_f(dt_dlss::compute_dlss_mip_lod_bias(640, 1920, true), 0.5f * std::log2f(1.0f / 3.0f)), "Ultra Performance 33.3% Balanced");
    expect(dt_dlss::compute_dlss_mip_lod_bias(200, 3840, true) == -1.5f, "extreme low scale Balanced clamps to -1.5");
    expect(dt_dlss::compute_dlss_mip_lod_bias(4000, 1000, true) == 0.0f, "supersampling >2x clamps to 0.0");
    // Explicit Full (1.0x) and Off modes
    expect(near_f(dt_dlss::compute_dlss_mip_lod_bias_for_mode(960, 1920, true, dt_dlss::kMipBiasFull), -1.0f), "Performance Full -> -1.0");
    expect(dt_dlss::compute_dlss_mip_lod_bias_for_mode(200, 3840, true, dt_dlss::kMipBiasFull) == -3.0f, "extreme low scale Full clamps to -3.0");
    expect(dt_dlss::compute_dlss_mip_lod_bias_for_mode(960, 1920, true, dt_dlss::kMipBiasOff) == 0.0f, "Off mode -> exact 0.0");

    // 3. Exact Dirt Town + sibling mod sampler classification
    dt_dlss::SdlGpuSamplerCreateInfo point_clamp{}; // renderer+0xbd0
    point_clamp.address_mode_u = point_clamp.address_mode_v = point_clamp.address_mode_w = 2u;
    expect(!dt_dlss::is_world_mipmapped_sampler(point_clamp), "stock point-clamp (0xbd0) excluded");

    dt_dlss::SdlGpuSamplerCreateInfo lin_clamp = point_clamp; // renderer+0xbd8
    lin_clamp.min_filter = 1u;
    lin_clamp.mag_filter = 1u;
    expect(!dt_dlss::is_world_mipmapped_sampler(lin_clamp), "stock linear-clamp no-mip (0xbd8) excluded");

    dt_dlss::SdlGpuSamplerCreateInfo world_trilin = lin_clamp; // renderer+0xbe0
    world_trilin.mipmap_mode = 1u;
    world_trilin.max_lod = 16.0f;
    expect(dt_dlss::is_world_mipmapped_sampler(world_trilin), "stock world trilinear (0xbe0) included");

    dt_dlss::SdlGpuSamplerCreateInfo noise_repeat{}; // renderer+0xbf0
    noise_repeat.min_filter = 1u;
    noise_repeat.mag_filter = 1u;
    expect(!dt_dlss::is_world_mipmapped_sampler(noise_repeat), "stock single-mip repeat (0xbf0) excluded");

    dt_dlss::SdlGpuSamplerCreateInfo imgui_lin = world_trilin; // ImGui 1.92.9 linear (min_lod=-1000)
    imgui_lin.min_lod = -1000.0f;
    imgui_lin.max_lod = 1000.0f;
    imgui_lin.max_anisotropy = 1.0f;
    expect(!dt_dlss::is_world_mipmapped_sampler(imgui_lin), "ImGui UI sampler (min_lod=-1000) excluded");

    dt_dlss::SdlGpuSamplerCreateInfo shadow_cmp = world_trilin;
    shadow_cmp.enable_compare = 1u;
    expect(!dt_dlss::is_world_mipmapped_sampler(shadow_cmp), "depth comparison sampler excluded");

    dt_dlss::SdlGpuSamplerCreateInfo mat_atlas{}; // mods/materials 1K PBR atlas
    mat_atlas.min_filter = 1u;
    mat_atlas.mag_filter = 1u;
    mat_atlas.mipmap_mode = 1u;
    mat_atlas.address_mode_w = 2u;
    mat_atlas.max_anisotropy = 8.0f;
    mat_atlas.max_lod = 1000.0f;
    mat_atlas.enable_anisotropy = 1u;
    mat_atlas.props = 42u;
    expect(dt_dlss::is_world_mipmapped_sampler(mat_atlas), "materials 1K PBR atlas sampler included");

    const auto biased = dt_dlss::make_biased_sampler_info(mat_atlas, -2.0f);
    expect(near_f(biased.mip_lod_bias, -2.0f), "make_biased_sampler_info applies bias delta");
    expect(biased.props == 0u, "make_biased_sampler_info clears caller props");
    expect(biased.enable_anisotropy == 1u && biased.max_anisotropy == 8.0f, "make_biased_sampler_info preserves anisotropy");
    expect(dt_dlss::make_biased_sampler_info(mat_atlas, -25.0f).mip_lod_bias == -16.0f, "D3D12 min bias clamp");

    // 4. Env kill-switch tokens
    expect(dt_dlss::env_token_is_disabled("0", 1), "env '0' disabled");
    expect(dt_dlss::env_token_is_disabled("OFF", 3), "env 'OFF' disabled");
    expect(dt_dlss::env_token_is_disabled("false", 5), "env 'false' disabled");
    expect(dt_dlss::env_token_is_disabled("No", 2), "env 'No' disabled");
    expect(!dt_dlss::env_token_is_disabled("1", 1), "env '1' enabled");
    expect(!dt_dlss::env_token_is_disabled("on", 2), "env 'on' enabled");
    expect(!dt_dlss::env_token_is_disabled("", 0), "empty env enabled");
}

void test_dlss_mip_bias_sampler_cache_lifecycle() {
    struct MockSdl {
        uintptr_t next_handle = 0x1000u;
        std::unordered_map<void*, std::pair<void*, dt_dlss::SdlGpuSamplerCreateInfo>> live;
        int double_frees = 0;
        int wrong_device_frees = 0;

        void* create(void* dev, const dt_dlss::SdlGpuSamplerCreateInfo* info) {
            void* h = reinterpret_cast<void*>(next_handle);
            next_handle += 0x10u;
            live[h] = {dev, *info};
            return h;
        }
        void release(void* dev, void* h) {
            auto it = live.find(h);
            if (it == live.end()) {
                ++double_frees;
                return;
            }
            if (it->second.first != dev)
                ++wrong_device_frees;
            live.erase(it);
        }
    } mock;

    auto create_fn = [&](void* d, const dt_dlss::SdlGpuSamplerCreateInfo* i) { return mock.create(d, i); };
    auto release_fn = [&](void* d, void* s) { mock.release(d, s); };

    dt_dlss::DlssMipBiasCache cache{};
    // Zero-initialized cache must start safely inactive.
    expect(cache.active_slot == 0u && cache.entry_count == 0u, "zero-init cache starts inactive");

    void* dev_a = reinterpret_cast<void*>(0xAAA0u);
    void* dev_b = reinterpret_cast<void*>(0xBBB0u);
    void* smp_world = reinterpret_cast<void*>(0x100u);
    void* smp_mat = reinterpret_cast<void*>(0x200u);
    void* smp_shadow = reinterpret_cast<void*>(0x300u);
    void* smp_imgui = reinterpret_cast<void*>(0x400u);
    void* smp_late = reinterpret_cast<void*>(0x500u);
    void* smp_dev_b = reinterpret_cast<void*>(0x600u);

    dt_dlss::SdlGpuSamplerCreateInfo world_info{};
    world_info.min_filter = world_info.mag_filter = world_info.mipmap_mode = 1u;
    world_info.max_lod = 16.0f;

    dt_dlss::SdlGpuSamplerCreateInfo shadow_info{};
    dt_dlss::SdlGpuSamplerCreateInfo imgui_info = world_info;
    imgui_info.min_lod = -1000.0f;
    imgui_info.max_lod = 1000.0f;

    expect(cache.register_sampler(dev_a, smp_world, world_info, create_fn), "register stock world sampler");
    expect(cache.register_sampler(dev_a, smp_mat, world_info, create_fn), "register materials atlas sampler");
    expect(!cache.register_sampler(dev_a, smp_shadow, shadow_info, create_fn), "reject shadow sampler");
    expect(!cache.register_sampler(dev_a, smp_imgui, imgui_info, create_fn), "reject ImGui sampler");
    expect(cache.register_sampler(dev_b, smp_dev_b, world_info, create_fn), "register second device sampler");
    expect(cache.entry_count == 3u && mock.live.empty(), "no clones allocated before DLSS activates");

    // Inactive -> zero substitution.
    dt_dlss::SdlGpuTextureSamplerBinding in_mix[3] = {
        {reinterpret_cast<void*>(1), smp_shadow},
        {reinterpret_cast<void*>(2), smp_world},
        {reinterpret_cast<void*>(3), smp_mat},
    };
    dt_dlss::SdlGpuTextureSamplerBinding out_buf[32]{};
    expect(!cache.substitute_bindings(in_mix, 3u, out_buf, 32u), "no substitution when DLSS inactive");

    // Activate DLSS Quality (mode 4, 1280/1920) on dev_a -> creates 2 clones (dev_b untouched).
    cache.sync_active(dev_a, 4u, 1280u, 1920u, true, create_fn, release_fn);
    expect(mock.live.size() == 2u && cache.clones_created == 2u, "Quality creates 2 clones for dev_a only");
    expect(cache.substitute_bindings(in_mix, 3u, out_buf, 32u), "Quality substitutes world+materials samplers");
    expect(out_buf[0].sampler == smp_shadow, "shadow sampler in slot 0 stays untouched");
    expect(out_buf[1].sampler != smp_world && mock.live.count(out_buf[1].sampler) == 1u, "world sampler substituted");
    expect(out_buf[2].sampler != smp_mat && mock.live.count(out_buf[2].sampler) == 1u, "materials sampler substituted");
    const float q_bias = mock.live[out_buf[1].sampler].second.mip_lod_bias;
    expect(std::fabs(q_bias - (0.5f * std::log2f(2.0f / 3.0f))) < 1e-4f, "Quality clone has exact Balanced mip_lod_bias");

    // Binding ONLY non-world samplers returns false (zero-copy fast path).
    dt_dlss::SdlGpuTextureSamplerBinding in_nonworld[2] = {
        {reinterpret_cast<void*>(1), smp_shadow},
        {reinterpret_cast<void*>(2), smp_imgui},
    };
    expect(!cache.substitute_bindings(in_nonworld, 2u, out_buf, 32u), "non-world bind does zero-copy passthrough");

    // Late-created world sampler while DLSS Quality is active eagerly gets its Quality clone.
    expect(cache.register_sampler(dev_a, smp_late, world_info, create_fn), "late register while active");
    expect(mock.live.size() == 3u, "late sampler eagerly cloned for active mode");

    // Switch to Performance (mode 2, 960/1920) -> 3 new clones at -2.0f.
    cache.sync_active(dev_a, 2u, 960u, 1920u, true, create_fn, release_fn);
    expect(mock.live.size() == 6u, "Performance adds 3 clones (total 6)");
    expect(cache.substitute_bindings(in_mix, 3u, out_buf, 32u), "Performance substitutes");
    expect(std::fabs(mock.live[out_buf[1].sampler].second.mip_lod_bias - (-0.5f)) < 1e-4f, "Performance clone Balanced bias == -0.5");

    // Switching back to Quality reuses cached clones (0 new creations).
    const uint64_t created_before = cache.clones_created;
    cache.sync_active(dev_a, 4u, 1280u, 1920u, true, create_fn, release_fn);
    expect(cache.clones_created == created_before, "switching back to cached preset creates 0 clones");

    // Window resize drifting bias > 0.05 on same mode refreshes cleanly with zero leaks.
    cache.sync_active(dev_a, 4u, 1100u, 1920u, true, create_fn, release_fn);
    expect(mock.live.size() == 6u && cache.clones_released == 3u, "bias drift replaces old clones cleanly");

    // Deactivate (Upscaler Off) -> reverts immediately to 0.0f stock samplers.
    cache.deactivate();
    expect(!cache.substitute_bindings(in_mix, 3u, out_buf, 32u), "deactivate reverts immediately to stock samplers");

    // Releasing one base sampler releases all its clones (Quality + Performance = 2).
    cache.unregister_sampler(dev_a, smp_late, release_fn);
    expect(mock.live.size() == 4u && cache.entry_count == 3u, "unregister releases all clones of smp_late");

    // Destroy dev_a -> releases remaining 4 clones of dev_a, leaves dev_b entry intact.
    cache.destroy_device(dev_a, release_fn);
    expect(mock.live.empty() && cache.entry_count == 1u, "destroy_device(dev_a) releases all dev_a clones");
    // Unregistering after destroy_device must NOT double-free!
    cache.unregister_sampler(dev_a, smp_world, release_fn);
    cache.destroy_device(dev_b, release_fn);
    expect(cache.entry_count == 0u && mock.live.empty(), "all devices torn down cleanly");
    expect(mock.double_frees == 0 && mock.wrong_device_frees == 0, "zero double-frees or cross-device frees");
    expect(cache.clones_created == cache.clones_released, "exact 1:1 clone creation/release balance (zero leaks)");

    // Overflow & binding-cap guards.
    for (size_t i = 0; i < dt_dlss::kMaxTrackedSamplers + 5u; ++i) {
        const bool ok = cache.register_sampler(dev_a, reinterpret_cast<void*>(0x8000u + i), world_info, create_fn);
        expect(ok == (i < dt_dlss::kMaxTrackedSamplers), "table capacity bounded cleanly");
    }
    expect(!cache.substitute_bindings(in_mix, dt_dlss::kMaxSubstitutedBindings + 1u, out_buf, dt_dlss::kMaxSubstitutedBindings),
           "oversized binding count safely bypassed");
    cache.destroy_device(dev_a, release_fn);
    std::printf("DLSS mip LOD bias math, filter, and zero-leak cache lifecycle tests passed.\n");
}

void test_dlss_fxaa_skip_contract() {
    const dt_dlss::FxaaSkipInputs steady{
        true,  // feature_enabled
        true,  // in_main_scene_post
        true,  // needs_motion
        false, // preset_dirty
        3u,    // present_status == 3 (steady-state presenting)
        1u,    // active_provider == provider_dlss
        true,  // has_present_output
        true,  // same_renderer_and_cmd
        true,  // dimensions_match
        true,  // target_is_frame_output
        true,  // composite_color_valid
    };
    expect(dt_dlss::should_skip_fxaa_pass(steady), "steady-state DLSS skips unused fxaa_fs");

    auto check_false = [&](auto mutator, const char* msg) {
        dt_dlss::FxaaSkipInputs x = steady;
        mutator(x);
        expect(!dt_dlss::should_skip_fxaa_pass(x), msg);
    };
    check_false([](auto& x) { x.feature_enabled = false; }, "DT_DLSS_SKIP_FXAA=0 runs stock FXAA");
    check_false([](auto& x) { x.in_main_scene_post = false; }, "backdrop pass (0xA39D85) runs stock FXAA");
    check_false([](auto& x) { x.needs_motion = false; }, "Upscaler Off runs stock FXAA");
    check_false([](auto& x) { x.preset_dirty = true; }, "preset switch frame runs stock FXAA");
    check_false([](auto& x) { x.present_status = 2u; }, "first/unverified DLSS frame runs stock FXAA");
    check_false([](auto& x) { x.present_status = 6u; }, "failed DLSS frame runs stock FXAA");
    check_false([](auto& x) { x.active_provider = 0u; }, "no provider runs stock FXAA");
    check_false([](auto& x) { x.has_present_output = false; }, "missing present output runs stock FXAA");
    check_false([](auto& x) { x.same_renderer_and_cmd = false; }, "mismatched renderer/cmd runs stock FXAA");
    check_false([](auto& x) { x.dimensions_match = false; }, "resize/mode-change frame runs stock FXAA");
    check_false([](auto& x) { x.target_is_frame_output = false; }, "non-output target runs stock FXAA");
    check_false([](auto& x) { x.composite_color_valid = false; }, "invalid composite source runs stock FXAA");

    // Tracker invariants: fallback blit redirect + on-demand screenshot materialization + backdrop clear.
    dt_dlss::FxaaSkipTracker tr{};
    void* ren = reinterpret_cast<void*>(0x1111u);
    void* cmd = reinterpret_cast<void*>(0x2222u);
    void* other_cmd = reinterpret_cast<void*>(0x3333u);

    expect(!tr.needs_blit_fallback_color(cmd, 10u), "fresh tracker needs no fallback");
    expect(!tr.needs_screenshot_materialize(ren), "fresh tracker needs no materialize");

    tr.record_skip(ren, cmd, 10u);
    expect(tr.skipped_passes == 1u, "skipped_passes incremented");
    expect(tr.needs_blit_fallback_color(cmd, 10u), "fallback triggers on matching (cmd, seq)");
    expect(!tr.needs_blit_fallback_color(other_cmd, 10u), "fallback ignores other cmd");
    expect(!tr.needs_blit_fallback_color(cmd, 12u), "fallback ignores other seq");
    expect(tr.needs_screenshot_materialize(ren), "screenshot materialization flagged after skip");

    tr.mark_materialized(ren);
    expect(!tr.needs_screenshot_materialize(ren) && tr.screenshot_materializations == 1u, "materialize clears flag");

    tr.record_skip(ren, cmd, 12u);
    tr.record_stock_run(ren); // e.g. backdrop or next non-DLSS frame refreshed renderer->0x138
    expect(!tr.needs_screenshot_materialize(ren), "stock run clears stale screenshot flag");
    expect(!tr.needs_blit_fallback_color(cmd, 12u), "stock run clears fallback flag");

    std::printf("DLSS fxaa_fs skip contract and render-graph safety tests passed.\n");
}

void test_mip_bias_env_parsing_and_custom_mv_queue() {
    // 1. Mip bias mode validation, env parsing, and [Env Locked] preview strings.
    expect(dt_dlss::is_valid_mip_bias_mode(0u) && dt_dlss::is_valid_mip_bias_mode(1u)
           && dt_dlss::is_valid_mip_bias_mode(2u) && !dt_dlss::is_valid_mip_bias_mode(3u),
           "mip bias mode validity bounds");
    uint8_t mode = 99u;
    expect(dt_dlss::parse_mip_bias_env_token("balanced", 8u, mode) && mode == dt_dlss::kMipBiasBalanced, "env balanced");
    expect(dt_dlss::parse_mip_bias_env_token("HALF", 4u, mode) && mode == dt_dlss::kMipBiasBalanced, "env half");
    expect(dt_dlss::parse_mip_bias_env_token("Full", 4u, mode) && mode == dt_dlss::kMipBiasFull, "env full");
    expect(dt_dlss::parse_mip_bias_env_token("1", 1u, mode) && mode == dt_dlss::kMipBiasFull, "env 1");
    expect(dt_dlss::parse_mip_bias_env_token("off", 3u, mode) && mode == dt_dlss::kMipBiasOff, "env off");
    expect(dt_dlss::parse_mip_bias_env_token("0", 1u, mode) && mode == dt_dlss::kMipBiasOff, "env 0");
    expect(dt_dlss::parse_mip_bias_env_token("2", 1u, mode) && mode == dt_dlss::kMipBiasOff, "env 2");
    expect(!dt_dlss::parse_mip_bias_env_token("bogus", 5u, mode), "invalid mip bias env rejected");
    expect(std::strstr(dt_dlss::mip_bias_mode_preview(dt_dlss::kMipBiasBalanced, true), "[Env Locked]") != nullptr,
           "env-locked balanced preview shows [Env Locked]");
    expect(std::strstr(dt_dlss::mip_bias_mode_preview(dt_dlss::kMipBiasOff, true), "[Env Locked]") != nullptr,
           "env-locked off preview shows [Env Locked]");
    expect(std::strstr(dt_dlss::mip_bias_mode_preview(dt_dlss::kMipBiasFull, false), "[Env Locked]") == nullptr,
           "unlocked preview omits [Env Locked]");

    // 2. Custom rigid MV queue ("dt.temporal_mv" v1): stride validation, basis identity normalization,
    //    duplicate suppression, consecutive-frame matching, and camera-origin anchor shift compensation.
    static dt_mv::CustomRigidQueue q{};
    q.reset();
    void* vb = reinterpret_cast<void*>(0x10000u);
    void* ib = reinterpret_cast<void*>(0x20000u);
    void* ren = reinterpret_cast<void*>(0x30000u);
    void* dep = reinterpret_cast<void*>(0x40000u);
    float mvp0[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    float mvp1[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0.25f,0,0,1};
    float zero_basis[12]{};
    double anc0[3] = {100.0, 2.0, -50.0};
    double anc1[3] = {101.0, 2.0, -50.5};
    float cam0[3] = {100.0f, 2.0f, -50.0f};
    float cam1[3] = {101.0f, 2.0f, -50.5f};
    float jit0[2] = {0.0f, -0.166667f};
    float jit1[2] = {-0.25f, 0.166667f};

    // Reject unsupported strides and bad index_size.
    expect(!q.enqueue(vb, ib, 0u, 0u, 24u, 1u, 300u, 0u, 0, 1u, 0u, mvp0, zero_basis, anc0), "stride 24 rejected");
    expect(!q.enqueue(vb, ib, 0u, 0u, 44u, 1u, 300u, 0u, 0, 1u, 0u, mvp0, zero_basis, anc0), "stride 44 rejected");
    expect(!q.enqueue(vb, ib, 0u, 0u, 32u, 2u, 300u, 0u, 0, 1u, 0u, mvp0, zero_basis, anc0), "index_size 2 rejected");
    expect(!q.enqueue(nullptr, ib, 0u, 0u, 32u, 1u, 300u, 0u, 0, 1u, 0u, mvp0, zero_basis, anc0), "null vb rejected");

    // Frame 10: enqueue 32-byte QH4M vehicle part + 28-byte stock-stride part + duplicate key.
    expect(q.enqueue(vb, ib, 0u, 0u, 32u, 1u, 300u, 0u, 0, 42u, 1u, mvp0, zero_basis, anc0), "32B part 1 enqueued");
    expect(q.enqueue(vb, ib, 0u, 0u, 28u, 0u, 120u, 300u, 0, 42u, 2u, mvp0, zero_basis, anc0), "28B part 2 enqueued");
    expect(q.enqueue(vb, ib, 0u, 0u, 32u, 1u, 60u, 420u, 0, 42u, 3u, mvp0, zero_basis, anc0), "dup part 3a enqueued");
    expect(q.enqueue(vb, ib, 0u, 0u, 32u, 1u, 60u, 420u, 0, 42u, 3u, mvp0, zero_basis, anc0), "dup part 3b enqueued");
    q.commit_pending(10u, ren, dep, 1920u, 1080u, jit0, cam0);
    expect(q.pending_count == 0u && q.current_frame().count == 3u, "pending committed and deduplicated");
    // Zeroed model_basis normalized to identity.
    expect(q.current_frame().draws[0].model_basis[0] == 1.0f
           && q.current_frame().draws[0].model_basis[5] == 1.0f
           && q.current_frame().draws[0].model_basis[10] == 1.0f,
           "zero model_basis normalized to identity");
    expect(q.current_frame().draws[2].duplicate == 1u, "duplicate key marked ambiguous");

    // Frame 12: part 1 moved (camera + vehicle moved), part 2 completely static on static camera test,
    // part 3 duplicate stays suppressed, part 4 teleported >64m relative to camera gets rejected.
    double anc_tp[3] = {500.0, 2.0, -50.0};
    expect(q.enqueue(vb, ib, 0u, 0u, 32u, 1u, 300u, 0u, 0, 42u, 1u, mvp1, zero_basis, anc1), "frame 12 part 1");
    expect(q.enqueue(vb, ib, 0u, 0u, 28u, 0u, 120u, 300u, 0, 42u, 2u, mvp0, zero_basis, anc0), "frame 12 part 2");
    expect(q.enqueue(vb, ib, 0u, 0u, 32u, 1u, 60u, 420u, 0, 42u, 3u, mvp1, zero_basis, anc1), "frame 12 part 3");
    q.commit_pending(12u, ren, dep, 1920u, 1080u, jit1, cam1);

    const auto& cur = q.current_frame();
    const auto& prev = q.previous_frame();
    const auto* m1 = dt_mv::CustomRigidQueue::find_match(prev, cur.draws[0].key, 0u);
    const auto* m2 = dt_mv::CustomRigidQueue::find_match(prev, cur.draws[1].key, 1u);
    const auto* m3 = dt_mv::CustomRigidQueue::find_match(prev, cur.draws[2].key, 2u);
    expect(m1 && m2 && m3, "all parts matched across frames");
    // Camera-origin shift compensation: anc1 - anc0 == cam1 - cam0 -> compensated jump == 0!
    expect(dt_mv::anchor_camera_compensated_jump_sq(cur.draws[0].anchor, m1->anchor, cam1, cam0) < 1e-9,
           "anchor shift tracking camera origin cancels to zero");
    expect(dt_mv::should_replay_custom_draw(cur.draws[0], *m1, cam1, cam0), "moving 32B part replays");
    // Bit-identical draw with static camera skips cleanly; non-static camera replays.
    expect(!dt_mv::should_replay_custom_draw(cur.draws[1], *m2, cam0, cam0), "bit-identical static draw skips");
    expect(dt_mv::should_replay_custom_draw(cur.draws[1], *m2, cam1, cam0), "camera-moved draw replays");
    // Duplicate in previous frame never replays.
    expect(!dt_mv::should_replay_custom_draw(cur.draws[2], *m3, cam1, cam0), "ambiguous duplicate suppressed");
    // Teleport >64m relative to camera is rejected cleanly.
    dt_mv::CustomRigidRecord tp_rec = cur.draws[0];
    tp_rec.anchor[0] = anc_tp[0];
    expect(!dt_mv::should_replay_custom_draw(tp_rec, *m1, cam1, cam0), "teleported vehicle history rejected");

    std::printf("DLSS mip-bias env lock and custom temporal MV queue tests passed.\n");
}

void test_dlss_async_init_state_machine() {
    // 1. DT_DLSS_SYNC_INIT env token parsing
    expect(dt_dlss::env_token_is_truthy("1", 1), "sync env '1' truthy");
    expect(dt_dlss::env_token_is_truthy("TRUE", 4), "sync env 'TRUE' truthy");
    expect(dt_dlss::env_token_is_truthy("On", 2), "sync env 'On' truthy");
    expect(dt_dlss::env_token_is_truthy("yes", 3), "sync env 'yes' truthy");
    expect(!dt_dlss::env_token_is_truthy("0", 1), "sync env '0' falsy");
    expect(!dt_dlss::env_token_is_truthy("false", 5), "sync env 'false' falsy");
    expect(!dt_dlss::env_token_is_truthy("", 0), "sync env empty falsy");

    // 2. settings.machine.toml quick-peek parser
    const char* toml_off = "render_scale = 100\ndt_upscaler_enabled = false # user off\n[graphics]\n";
    const char* toml_on = "dt_upscaler_enabled = true\n";
    const char* toml_comment = "# dt_upscaler_enabled = false\nrender_scale = 67\n";
    const char* toml_section = "[other]\ndt_upscaler_enabled = false\n";
    const char* toml_zero = "  dt_upscaler_enabled=0  \r\n";
    expect(dt_dlss::toml_disables_upscaler(toml_off, std::strlen(toml_off)), "root false disables preload");
    expect(!dt_dlss::toml_disables_upscaler(toml_on, std::strlen(toml_on)), "root true enables preload");
    expect(!dt_dlss::toml_disables_upscaler(toml_comment, std::strlen(toml_comment)), "commented false ignored");
    expect(!dt_dlss::toml_disables_upscaler(toml_section, std::strlen(toml_section)), "section key ignored");
    expect(dt_dlss::toml_disables_upscaler(toml_zero, std::strlen(toml_zero)), "root 0 disables preload");
    expect(!dt_dlss::toml_disables_upscaler("", 0), "empty toml defaults enabled");

    // 3. Single-threaded deterministic lifecycle: Idle -> Preloading -> PreloadReady -> Initing -> Ready -> Adopt -> Reset
    dt_dlss::NgxAsyncInitMachine m{};
    m.reset();
    void* sdl_a = reinterpret_cast<void*>(0xA001u);
    void* d3d_a = reinterpret_cast<void*>(0xD001u);
    expect(m.current_phase() == dt_dlss::kNgxPhaseIdle, "starts Idle");
    expect(m.poll_open_status() == dt_dlss::kNgxOpenPending, "Idle polls Pending");
    expect(!m.try_submit_device(sdl_a, d3d_a), "cannot submit device while Idle");

    expect(m.try_begin_preload(), "Idle -> Preloading succeeds once");
    expect(!m.try_begin_preload(), "duplicate begin_preload rejected");
    expect(m.current_phase() == dt_dlss::kNgxPhasePreloading, "phase is Preloading");
    expect(m.poll_open_status() == dt_dlss::kNgxOpenPending, "Preloading polls Pending");

    // Thread spawn failure rollback -> Idle
    m.abort_begin_preload();
    expect(m.current_phase() == dt_dlss::kNgxPhaseIdle, "abort rolls back to Idle");
    expect(m.try_begin_preload(), "retry begin_preload succeeds after abort");

    // Worker finishes Phase 1 -> PreloadReady
    m.worker_mark_preload_ready();
    expect(m.current_phase() == dt_dlss::kNgxPhasePreloadReady, "Preloading -> PreloadReady");
    expect(m.poll_open_status() == dt_dlss::kNgxOpenPending, "PreloadReady polls Pending");

    // Main thread submits ID3D12Device* once (second submit rejected)
    expect(m.try_submit_device(sdl_a, d3d_a), "submit device succeeds once");
    expect(!m.try_submit_device(sdl_a, d3d_a), "duplicate submit rejected");
    void* got_sdl = nullptr;
    void* got_d3d = nullptr;
    expect(m.claim_submitted_device(got_sdl, got_d3d), "worker claims submitted device");
    expect(got_sdl == sdl_a && got_d3d == d3d_a, "claimed device pointers match");
    expect(!m.claim_submitted_device(got_sdl, got_d3d), "device cannot be double-claimed");

    expect(m.worker_begin_init(), "worker enters Initing");
    expect(m.current_phase() == dt_dlss::kNgxPhaseIniting, "phase is Initing");
    expect(m.poll_open_status() == dt_dlss::kNgxOpenPending, "Initing polls Pending (non-blocking passthrough)");

    m.worker_publish_ready();
    expect(m.current_phase() == dt_dlss::kNgxPhaseReady, "phase is Ready");
    expect(m.poll_open_status() == dt_dlss::kNgxOpenReady, "Ready polls Ready");
    expect(m.try_adopt_ready_session(), "main thread adopts session once");
    expect(m.is_session_adopted(), "session_adopted flag set");
    expect(!m.try_adopt_ready_session(), "cannot double-adopt session");

    // Reset after DestroyGPUDevice allows clean second lifecycle
    m.reset();
    expect(m.current_phase() == dt_dlss::kNgxPhaseIdle && !m.is_session_adopted(), "reset returns to Idle");

    // 4. Phase 1 early submit + Phase 1 failure -> 1:1 COM release (no leak)
    expect(m.try_begin_preload(), "second lifecycle Preloading");
    expect(m.try_submit_device(sdl_a, d3d_a), "submit during Preloading succeeds");
    // Simulate Phase 1 failure before worker claims device -> shutdown claims leftover cleanly!
    m.worker_publish_failed();
    expect(m.poll_open_status() == dt_dlss::kNgxOpenFailed, "Failed polls Failed");
    got_sdl = got_d3d = nullptr;
    expect(m.claim_submitted_device(got_sdl, got_d3d) && got_d3d == d3d_a,
           "shutdown reclaims unconsumed device on Phase 1 failure (zero COM leak)");

    // 5. Multithreaded ASan+UBSan stress test: 200 concurrent preload/handoff/cancel/fail cycles
    //    verifying exact 1:1 COM AddRef/Release balance and release/acquire publication order.
    std::atomic<int> com_refs{0};
    for (int iter = 0; iter < 200; ++iter) {
        m.reset();
        const int mode = iter % 4; // 0=ready, 1=phase1 fail, 2=cancel before submit, 3=cancel during init
        uint64_t staged_payload = 0u;
        expect(m.try_begin_preload(), "stress begin preload");

        std::thread worker([&]() {
            if (mode == 1) {
                void* s = nullptr;
                void* d = nullptr;
                if (m.claim_submitted_device(s, d) && d)
                    com_refs.fetch_sub(1, std::memory_order_acq_rel);
                m.worker_publish_failed();
                return;
            }
            m.worker_mark_preload_ready();
            void* s = nullptr;
            void* d = nullptr;
            while (!m.is_cancelled() && !m.claim_submitted_device(s, d)) {
                std::this_thread::yield();
            }
            if (m.is_cancelled()) {
                if (d)
                    com_refs.fetch_sub(1, std::memory_order_acq_rel);
                void* s2 = nullptr;
                void* d2 = nullptr;
                if (m.claim_submitted_device(s2, d2) && d2)
                    com_refs.fetch_sub(1, std::memory_order_acq_rel);
                m.worker_publish_cancelled();
                return;
            }
            if (!m.worker_begin_init()) {
                com_refs.fetch_sub(1, std::memory_order_acq_rel);
                m.worker_publish_cancelled();
                return;
            }
            if (mode == 3) {
                while (!m.is_cancelled())
                    std::this_thread::yield();
                com_refs.fetch_sub(1, std::memory_order_acq_rel);
                m.worker_publish_cancelled();
                return;
            }
            staged_payload = 0xDEADBEEF00000000ull | static_cast<uint64_t>(iter);
            m.worker_publish_ready();
        });

        if (mode == 2) {
            m.request_cancel();
        } else {
            com_refs.fetch_add(1, std::memory_order_acq_rel);
            if (!m.try_submit_device(sdl_a, d3d_a)) {
                com_refs.fetch_sub(1, std::memory_order_acq_rel);
            }
            if (mode == 3) {
                while (m.current_phase() != dt_dlss::kNgxPhaseIniting && m.current_phase() != dt_dlss::kNgxPhaseIdle)
                    std::this_thread::yield();
                m.request_cancel();
            }
        }

        if (mode == 0) {
            while (m.poll_open_status() == dt_dlss::kNgxOpenPending)
                std::this_thread::yield();
            expect(m.poll_open_status() == dt_dlss::kNgxOpenReady, "stress normal mode reaches Ready");
            expect(m.try_adopt_ready_session(), "stress adopt succeeds");
            expect(staged_payload == (0xDEADBEEF00000000ull | static_cast<uint64_t>(iter)),
                   "release/acquire publishes staged payload without torn read");
            com_refs.fetch_sub(1, std::memory_order_acq_rel); // adopted session closed
        }

        worker.join();
        // Shutdown reclamation matches dt_ngx_shutdown_async().
        void* leftover_s = nullptr;
        void* leftover_d = nullptr;
        if (m.claim_submitted_device(leftover_s, leftover_d) && leftover_d)
            com_refs.fetch_sub(1, std::memory_order_acq_rel);
        if (m.current_phase() == dt_dlss::kNgxPhaseReady && !m.is_session_adopted())
            com_refs.fetch_sub(1, std::memory_order_acq_rel);
    }
    expect(com_refs.load(std::memory_order_acquire) == 0,
           "exact 1:1 COM AddRef/Release balance across 200 concurrent async cycles");
    std::printf("DLSS async preload/init state machine & multithreaded stress tests passed.\n");
}

void test_world_vec_abi_decoding() {
    constexpr size_t kDrawStride = 0x120u;
    constexpr size_t kRangeStride = 16u;
    constexpr size_t kAvatarStride = 32u;
    alignas(16) uint8_t draw_buf[kDrawStride * 4]{};
    alignas(16) uint8_t range_buf[kRangeStride * 3]{};
    alignas(16) uint8_t avatar_buf[kAvatarStride * 2]{};
    const auto draw_base = reinterpret_cast<uintptr_t>(draw_buf);
    const auto range_base = reinterpret_cast<uintptr_t>(range_buf);
    const auto avatar_base = reinterpret_cast<uintptr_t>(avatar_buf);

    auto decode_count = [](uintptr_t first, uintptr_t second, size_t elem_size, bool size_abi) -> size_t {
        if (!first)
            return 0u;
        if (size_abi)
            return static_cast<size_t>(second);
        return second >= first ? static_cast<size_t>((second - first) / elem_size) : 0u;
    };

    // Legacy {begin, end, cap}
    expect(decode_count(draw_base, draw_base + 4u * kDrawStride, kDrawStride, false) == 4u, "legacy draw count");
    expect(decode_count(range_base, range_base + 3u * kRangeStride, kRangeStride, false) == 3u, "legacy tow range count");
    expect(decode_count(avatar_base, avatar_base + 2u * kAvatarStride, kAvatarStride, false) == 2u, "legacy avatar count");
    expect(decode_count(draw_base, draw_base - kDrawStride, kDrawStride, false) == 0u, "legacy inverted pointers");

    // Staging 4 (27601761) {data, size, cap}
    expect(decode_count(draw_base, 4u, kDrawStride, true) == 4u, "size-abi draw count");
    expect(decode_count(range_base, 3u, kRangeStride, true) == 3u, "size-abi tow range count");
    expect(decode_count(avatar_base, 2u, kAvatarStride, true) == 2u, "size-abi avatar count");
    expect(decode_count(0u, 5u, kDrawStride, true) == 0u, "size-abi null data");
    std::printf("World {begin,end,cap} vs {data,size,cap} ABI decoding tests passed.\n");
}

} // namespace

int main() {
    test_camera_motion_equivalence();
    test_viewport_fold_equivalence();
    test_rg16f_precision();
    test_camera_cut_roll();
    test_dlss_mip_lod_bias_math_and_filter();
    test_dlss_mip_bias_sampler_cache_lifecycle();
    test_dlss_fxaa_skip_contract();
    test_mip_bias_env_parsing_and_custom_mv_queue();
    test_dlss_async_init_state_machine();
    test_world_vec_abi_decoding();
    if (failures != 0) {
        std::fprintf(stderr, "TOTAL FAILURES: %d\n", failures);
        return 1;
    }
    std::printf("ALL DLSS MATH & OPTIMIZATION TESTS PASSED!\n");
    return 0;
}
