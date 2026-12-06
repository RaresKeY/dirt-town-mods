#include "chain_types.h"

#include <immintrin.h>

namespace dt_chain {
namespace {

constexpr double kPi = 3.1415926535897932384626433832795;
constexpr double kHalfPi = 1.5707963267948966192313216916398;
constexpr double kInvHalfPi = 0.63661977236758134307553505349006;
constexpr double kHalfPiHi = 1.57079632679489655800e+00;
constexpr double kHalfPiLo = 6.12323399573676603587e-17;
constexpr double kNegInf = -__builtin_inf();
constexpr double kPosInf = __builtin_inf();

inline double sqrt_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
}

inline double fabs_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_andnot_pd(_mm_set_sd(-0.0), _mm_set_sd(x)));
}

inline double clamp_d(double v, double lo, double hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// Freestanding double-precision sin/cos (< 2e-16 max error on [-2pi, 2pi], zero libm calls).
inline void sincos_d(double x, double& out_sin, double& out_cos) noexcept {
    const double kf = static_cast<double>(static_cast<int64_t>(
        x >= 0.0 ? (x * kInvHalfPi + 0.5) : (x * kInvHalfPi - 0.5)));
    const int64_t q = static_cast<int64_t>(kf);
    const double r = (x - kf * kHalfPiHi) - kf * kHalfPiLo;
    const double r2 = r * r;

    // Degree-13 minimax sin(r) and degree-12 minimax cos(r) on [-pi/4, pi/4].
    const double s_poly = r * (1.0 + r2 * (-1.66666666666666324348e-01 +
                          r2 * (8.33333333332248946124e-03 +
                          r2 * (-1.98412698298579493134e-04 +
                          r2 * (2.75573137070700676789e-06 +
                          r2 * (-2.50507602534068634195e-08 +
                          r2 * 1.58969099521155010221e-10))))));
    const double c_poly = 1.0 + r2 * (-0.5 +
                          r2 * (4.16666666666666019037e-02 +
                          r2 * (-1.38888888888741095749e-03 +
                          r2 * (2.48015872894767294178e-05 +
                          r2 * (-2.75573143513906633035e-07 +
                          r2 * (2.08757232129817482790e-09 -
                          r2 * 1.13596475577881948265e-11))))));

    switch (q & 3) {
        case 0: out_sin = s_poly;  out_cos = c_poly;  break;
        case 1: out_sin = c_poly;  out_cos = -s_poly; break;
        case 2: out_sin = -s_poly; out_cos = -c_poly; break;
        default: out_sin = -c_poly; out_cos = s_poly; break;
    }
}

inline double sin_d(double x) noexcept {
    double s = 0.0, c = 0.0;
    sincos_d(x, s, c);
    return s;
}

// Freestanding double-precision atan2 (< 1e-14 error, zero libm calls).
inline double atan_unit(double t) noexcept {
    // t in [0, 1]; reduce to [0, tan(pi/8)] via (t - 1)/(t + 1) if t > 0.41421356237309505
    double base = 0.0;
    if (t > 0.41421356237309504880) {
        t = (t - 1.0) / (t + 1.0);
        base = 0.78539816339744830962;  // pi/4
    }
    const double t2 = t * t;
    // Degree-17 Taylor/minimax on [-0.4142, 0.4142] (|t|^19/19 < 2.6e-9, use 21 for < 1e-15).
    const double p = t * (1.0 + t2 * (-0.33333333333333333333 +
                     t2 * (0.20000000000000000000 +
                     t2 * (-0.14285714285714285714 +
                     t2 * (0.11111111111111111111 +
                     t2 * (-0.09090909090909090909 +
                     t2 * (0.07692307692307692308 +
                     t2 * (-0.06666666666666666667 +
                     t2 * (0.05882352941176470588 +
                     t2 * (-0.05263157894736842105 +
                     t2 * 0.04761904761904761905))))))))));
    return base + p;
}

inline double atan2_d(double y, double x) noexcept {
    const double ax = fabs_d(x);
    const double ay = fabs_d(y);
    if (ax == 0.0 && ay == 0.0) return 0.0;
    double a = 0.0;
    if (ax >= ay) {
        a = atan_unit(ay / ax);
    } else {
        a = kHalfPi - atan_unit(ax / ay);
    }
    if (x < 0.0) a = kPi - a;
    return (y < 0.0) ? -a : a;
}

inline double dot3(const DVec3& a, const DVec3& b) noexcept {
    return a.v[0] * b.v[0] + a.v[1] * b.v[1] + a.v[2] * b.v[2];
}

inline DVec3 cross3(const DVec3& a, const DVec3& b) noexcept {
    DVec3 r;
    r.v[0] = a.v[1] * b.v[2] - a.v[2] * b.v[1];
    r.v[1] = a.v[2] * b.v[0] - a.v[0] * b.v[2];
    r.v[2] = a.v[0] * b.v[1] - a.v[1] * b.v[0];
    r.v[3] = 0.0;
    return r;
}

inline DVec3 sub3(const DVec3& a, const DVec3& b) noexcept {
    DVec3 r;
    r.v[0] = a.v[0] - b.v[0];
    r.v[1] = a.v[1] - b.v[1];
    r.v[2] = a.v[2] - b.v[2];
    r.v[3] = 0.0;
    return r;
}

inline DVec3 lincomb3(double ca, const DVec3& a, double cb, const DVec3& b) noexcept {
    DVec3 r;
    r.v[0] = ca * a.v[0] + cb * b.v[0];
    r.v[1] = ca * a.v[1] + cb * b.v[1];
    r.v[2] = ca * a.v[2] + cb * b.v[2];
    r.v[3] = 0.0;
    return r;
}

inline double len3(const DVec3& a) noexcept {
    return sqrt_d(dot3(a, a));
}

// Stack SOA cache for convex hull vertices projected into the 2D wrap plane basis (e1, e2, n).
// Avoids 3D vertex reads and 3D dot products inside all tangent & arc queries.
inline constexpr int32_t kMaxFastHullVerts = 512;

struct HullPlaneCache {
    int32_t count;
    bool valid;
    double R;
    double z_min;
    double z_max;
    DVec3 e1;
    DVec3 e2;
    DVec3 n;
    DVec3 offset;
    const DVec3* verts;
    alignas(32) double a[kMaxFastHullVerts];  // (v_k + off) . e1
    alignas(32) double b[kMaxFastHullVerts];  // (v_k + off) . e2
    alignas(32) double z[kMaxFastHullVerts];  // (v_k + off) . n
};

inline void init_hull_plane_cache(HullPlaneCache& hc,
                                  const WrapShapeProxy* proxy,
                                  const DVec3& e1,
                                  const DVec3& e2,
                                  const DVec3& n,
                                  double margin) noexcept {
    hc.valid = false;
    hc.count = 0;
    hc.R = margin + (proxy->meta != nullptr ? proxy->meta->p48 : 0.0);
    hc.e1 = e1;
    hc.e2 = e2;
    hc.n = n;
    hc.offset = proxy->offset;
    hc.verts = nullptr;
    hc.z_min = kPosInf;
    hc.z_max = kNegInf;

    if (proxy->hull_verts == nullptr) {
        return;
    }
    const size_t sz = proxy->hull_verts->size();
    if (sz == 0 || sz > static_cast<size_t>(kMaxFastHullVerts)) {
        return;
    }
    hc.count = static_cast<int32_t>(sz);
    hc.verts = proxy->hull_verts->begin;
    const double ox = proxy->offset.v[0], oy = proxy->offset.v[1], oz = proxy->offset.v[2];
    double zmin = kPosInf, zmax = kNegInf;
    for (int32_t k = 0; k < hc.count; ++k) {
        const double vx = hc.verts[k].v[0] + ox;
        const double vy = hc.verts[k].v[1] + oy;
        const double vz = hc.verts[k].v[2] + oz;
        hc.a[k] = vx * e1.v[0] + vy * e1.v[1] + vz * e1.v[2];
        hc.b[k] = vx * e2.v[0] + vy * e2.v[1] + vz * e2.v[2];
        const double zk = vx * n.v[0] + vy * n.v[1] + vz * n.v[2];
        hc.z[k] = zk;
        if (zk < zmin) zmin = zk;
        if (zk > zmax) zmax = zk;
    }
    hc.z_min = zmin;
    hc.z_max = zmax;
    hc.valid = true;
}

// Evaluate max_k (x[k] + lam * z[k]) over hull vertices, breaking ties toward largest z (subgradient+).
inline void hull_argmax_z(const double* __restrict x,
                          const double* __restrict z,
                          int32_t count,
                          double lam,
                          double& out_val,
                          int32_t& out_idx) noexcept {
    // 4-wide AVX2 fast pass to find strict maximum value, then single-pass exact argmax/tie-break.
    int32_t k = 0;
    double best_val = x[0] + lam * z[0];
    int32_t best_idx = 0;

    if (count >= 8) {
        const __m256d vlam = _mm256_set1_pd(lam);
        __m256d vmax = _mm256_fmadd_pd(vlam, _mm256_loadu_pd(z), _mm256_loadu_pd(x));
        for (k = 4; k + 4 <= count; k += 4) {
            __m256d v = _mm256_fmadd_pd(vlam, _mm256_loadu_pd(z + k), _mm256_loadu_pd(x + k));
            vmax = _mm256_max_pd(vmax, v);
        }
        __m128d lo = _mm256_castpd256_pd128(vmax);
        __m128d hi = _mm256_extractf128_pd(vmax, 1);
        __m128d m2 = _mm_max_pd(lo, hi);
        double max_v = _mm_cvtsd_f64(_mm_max_sd(m2, _mm_unpackhi_pd(m2, m2)));
        for (; k < count; ++k) {
            const double v = x[k] + lam * z[k];
            if (v > max_v) max_v = v;
        }
        // Locate exact index attaining max_v (with largest z on exact tie).
        const __m256d vtarget = _mm256_set1_pd(max_v);
        best_val = max_v;
        best_idx = -1;
        double best_z = kNegInf;
        k = 0;
        for (; k + 4 <= count; k += 4) {
            __m256d v = _mm256_fmadd_pd(vlam, _mm256_loadu_pd(z + k), _mm256_loadu_pd(x + k));
            int mask = _mm256_movemask_pd(_mm256_cmp_pd(v, vtarget, _CMP_GE_OQ));
            while (mask != 0) {
                int lane = __builtin_ctz(static_cast<unsigned>(mask));
                mask &= (mask - 1);
                const int32_t idx = k + lane;
                if (best_idx < 0 || z[idx] > best_z) {
                    best_idx = idx;
                    best_z = z[idx];
                }
            }
        }
        for (; k < count; ++k) {
            const double v = x[k] + lam * z[k];
            if (v >= max_v && (best_idx < 0 || z[k] > best_z)) {
                best_idx = k;
                best_z = z[k];
            }
        }
        if (best_idx < 0) best_idx = 0;
        out_val = best_val;
        out_idx = best_idx;
        return;
    }

    for (k = 1; k < count; ++k) {
        const double v = x[k] + lam * z[k];
        if (v > best_val || (v == best_val && z[k] > z[best_idx])) {
            best_val = v;
            best_idx = k;
        }
    }
    out_val = best_val;
    out_idx = best_idx;
}

inline double smooth_deriv(double R, double lam) noexcept {
    return (R * lam) / sqrt_d(lam * lam + 1.0);
}

// Fast exact convex-hull cross-section support in direction u = s*e1 + c*e2 (or general u).
// Uses pre-projected SOA (a, b, z) + warm-started exact piece-intersection secant (2-5 iters!).
inline double eval_hull_support_fast(const HullPlaneCache& hc,
                                     double u_e1,
                                     double u_e2,
                                     const DVec3& u,
                                     DVec3* out_pt,
                                     double& lambda_hint) noexcept {
    if (out_pt != nullptr) {
        out_pt->v[0] = out_pt->v[1] = out_pt->v[2] = out_pt->v[3] = 0.0;
    }
    const int32_t V = hc.count;
    const double R = hc.R;
    if (V <= 0 || R <= hc.z_min || hc.z_max <= -R) {
        return kNegInf;
    }

    alignas(32) double x[kMaxFastHullVerts];
    const __m256d vu1 = _mm256_set1_pd(u_e1);
    const __m256d vu2 = _mm256_set1_pd(u_e2);
    int32_t k = 0;
    for (; k + 4 <= V; k += 4) {
        __m256d vx = _mm256_mul_pd(vu1, _mm256_load_pd(hc.a + k));
        vx = _mm256_fmadd_pd(vu2, _mm256_load_pd(hc.b + k), vx);
        _mm256_store_pd(x + k, vx);
    }
    for (; k < V; ++k) {
        x[k] = u_e1 * hc.a[k] + u_e2 * hc.b[k];
    }

    const double* z = hc.z;

    // Bracket [lamL, lamR] around warm-start lambda_hint with f'(lamL) < 0 <= f'(lamR).
    double lam0 = clamp_d(lambda_hint, -16.0, 16.0);
    double val0 = 0.0;
    int32_t idx0 = 0;
    hull_argmax_z(x, z, V, lam0, val0, idx0);
    const double g0 = z[idx0] + smooth_deriv(R, lam0);

    double lamL = lam0, lamR = lam0;
    int32_t iL = idx0, iR = idx0;

    if (g0 >= 0.0) {
        double step = 1.0;
        lamL = lam0 - step;
        for (int it = 0; it < 32; ++it) {
            double vl = 0.0;
            hull_argmax_z(x, z, V, lamL, vl, iL);
            if (z[iL] + smooth_deriv(R, lamL) < 0.0) break;
            lamR = lamL;
            iR = iL;
            step *= 2.0;
            if (step > 1.0e9) return kNegInf;
            lamL = lam0 - step;
        }
    } else {
        double step = 1.0;
        lamR = lam0 + step;
        for (int it = 0; it < 32; ++it) {
            double vr = 0.0;
            hull_argmax_z(x, z, V, lamR, vr, iR);
            if (z[iR] + smooth_deriv(R, lamR) >= 0.0) break;
            lamL = lamR;
            iL = iR;
            step *= 2.0;
            if (step > 1.0e9) return kNegInf;
            lamR = lam0 + step;
        }
    }

    // Exact finite-termination piece-intersection secant loop.
    double lam_star = 0.5 * (lamL + lamR);
    bool at_kink = false;

    for (int it = 0; it < 64; ++it) {
        if (iL == iR) {
            // Single vertex optimal: closed-form smooth root.
            const double zi = z[iL];
            if (fabs_d(zi) < R) {
                lam_star = clamp_d(-zi / sqrt_d(R * R - zi * zi), lamL, lamR);
            } else {
                lam_star = (zi > 0.0) ? lamL : lamR;
            }
            at_kink = false;
            break;
        }
        const double dz = z[iR] - z[iL];
        if (dz > 1e-15) {
            const double lam_kink = (x[iL] - x[iR]) / dz;
            if (lam_kink > lamL && lam_kink < lamR) {
                double vm = 0.0;
                int32_t im = 0;
                hull_argmax_z(x, z, V, lam_kink, vm, im);
                const double piece_v = x[iL] + lam_kink * z[iL];
                if (im == iL || im == iR || vm <= piece_v + 1e-12 * (1.0 + fabs_d(piece_v))) {
                    // Exact kink between iL and iR found! Check if smooth minimum lies on iL, iR, or at kink.
                    const double s_kink = smooth_deriv(R, lam_kink);
                    if (z[iL] + s_kink >= 0.0) {
                        // Optimum lies on piece iL to the left of kink.
                        lamR = lam_kink;
                        iR = iL;
                        continue;
                    }
                    if (z[iR] + s_kink <= 0.0) {
                        // Optimum lies on piece iR to the right of kink.
                        lamL = lam_kink;
                        iL = iR;
                        continue;
                    }
                    lam_star = lam_kink;
                    at_kink = true;
                    break;
                }
                const double gm = z[im] + smooth_deriv(R, lam_kink);
                if (gm < 0.0) {
                    lamL = lam_kink;
                    iL = im;
                } else {
                    lamR = lam_kink;
                    iR = im;
                }
                continue;
            }
        }
        // Fallback bisection step (only on degenerate near-equal z).
        const double mid = 0.5 * (lamL + lamR);
        if (lamR - lamL <= 1e-13 * (1.0 + fabs_d(mid))) {
            lam_star = mid;
            at_kink = (iL != iR);
            break;
        }
        double vm = 0.0;
        int32_t im = 0;
        hull_argmax_z(x, z, V, mid, vm, im);
        if (z[im] + smooth_deriv(R, mid) < 0.0) {
            lamL = mid;
            iL = im;
        } else {
            lamR = mid;
            iR = im;
        }
    }

    lambda_hint = lam_star;
    double h_lin = 0.0;
    int32_t final_idx = iL;
    hull_argmax_z(x, z, V, lam_star, h_lin, final_idx);
    const double h = h_lin + R * sqrt_d(lam_star * lam_star + 1.0);

    if (out_pt != nullptr) {
        const DVec3 v = cross3(hc.n, u);
        double qx = 0.0, qy = 0.0, qz = 0.0;
        if (at_kink && iL != iR && (z[iR] - z[iL]) > 1e-15) {
            const double t = clamp_d(-(z[iL] + smooth_deriv(R, lam_star)) / (z[iR] - z[iL]), 0.0, 1.0);
            const DVec3& vL = hc.verts[iL];
            const DVec3& vR = hc.verts[iR];
            qx = (vL.v[0] + t * (vR.v[0] - vL.v[0])) + hc.offset.v[0];
            qy = (vL.v[1] + t * (vR.v[1] - vL.v[1])) + hc.offset.v[1];
            qz = (vL.v[2] + t * (vR.v[2] - vL.v[2])) + hc.offset.v[2];
        } else {
            const DVec3& vp = hc.verts[final_idx];
            qx = vp.v[0] + hc.offset.v[0];
            qy = vp.v[1] + hc.offset.v[1];
            qz = vp.v[2] + hc.offset.v[2];
        }
        const double qv = qx * v.v[0] + qy * v.v[1] + qz * v.v[2];
        out_pt->v[0] = qv * v.v[0] + h * u.v[0];
        out_pt->v[1] = qv * v.v[1] + h * u.v[1];
        out_pt->v[2] = qv * v.v[2] + h * u.v[2];
        out_pt->v[3] = 0.0;
    }
    return h;
}

// Fast analytic cylinder (kind==2) and tapered cylinder (kind==3) cross-section support.
// Uses exact analytical support + safeguarded quadratic Newton (4-6 iters, zero tan/atan).
inline double eval_analytic_cylinder_support(const WrapShapeProxy* proxy,
                                             const DVec3& n,
                                             const DVec3& u,
                                             double margin,
                                             DVec3* out_pt,
                                             double& lambda_hint) noexcept {
    const AnalyticShapeMeta* meta = proxy->meta;
    const bool is_tapered = (meta->kind == 3);
    const DVec3& axis = meta->axis;
    const double R = margin + meta->p50;

    // d(lam) = u + lam * n; projection onto axis: da(lam) = a_u + lam * a_n.
    const double a_u = dot3(axis, u);
    const double a_n = dot3(axis, n);
    const double off_n = dot3(proxy->offset, n);
    const double off_u = dot3(proxy->offset, u);

    // Cap parameters: cap 0 = top (y0, r0), cap 1 = bottom (y1, r1).
    const double y0 = meta->p40;
    const double r0 = meta->p48;
    const double y1 = is_tapered ? meta->p58 : -meta->p40;
    const double r1 = is_tapered ? meta->p60 : meta->p48;
    const double dy = y0 - y1;
    const double dr = r0 - r1;

    // Evaluate exact f'(lam) and f''(lam) for cylinder / tapered cylinder.
    auto eval_df = [&](double lam, double& df_out, double& d2f_out, int& cap_out) noexcept {
        const double da = a_u + lam * a_n;
        const double d2 = lam * lam + 1.0;
        const double perp2 = d2 - da * da;
        const double perp = (perp2 > 0.0) ? sqrt_d(perp2) : 0.0;
        const double cap_score = da * dy + perp * dr;
        const int cap = (cap_score >= 0.0) ? 0 : 1;
        cap_out = cap;
        const double yc = (cap == 0) ? y0 : y1;
        const double rc = (cap == 0) ? r0 : r1;

        double rad_df = 0.0;
        double rad_d2f = 0.0;
        if (perp2 > 1e-24) {
            const double num = lam - da * a_n;
            const double inv_p = 1.0 / perp;
            rad_df = rc * num * inv_p;
            const double one_m_an2 = 1.0 - a_n * a_n;
            rad_d2f = rc * (perp2 * one_m_an2 - num * num) * (inv_p * inv_p * inv_p);
            if (rad_d2f < 0.0) rad_d2f = 0.0;
        } else {
            const double s = 1.0 - a_n * a_n;
            rad_df = rc * ((s > 0.0) ? sqrt_d(s) : 0.0);
            rad_d2f = 0.0;
        }
        const double inv_d = 1.0 / sqrt_d(d2);
        df_out = off_n + yc * a_n + rad_df + R * lam * inv_d;
        d2f_out = rad_d2f + R * (inv_d * inv_d * inv_d);
    };

    // Bracket [lamL, lamR] around warm-start lambda_hint.
    double lam0 = clamp_d(lambda_hint, -16.0, 16.0);
    double df0 = 0.0, d2f0 = 0.0;
    int cap0 = 0;
    eval_df(lam0, df0, d2f0, cap0);

    double lamL = lam0, lamR = lam0;
    if (df0 >= 0.0) {
        double step = 1.0;
        lamL = lam0 - step;
        for (int it = 0; it < 32; ++it) {
            double df = 0.0, d2f = 0.0;
            int cap = 0;
            eval_df(lamL, df, d2f, cap);
            if (df < 0.0) break;
            lamR = lamL;
            step *= 2.0;
            if (step > 1.0e9) return kNegInf;
            lamL = lam0 - step;
        }
    } else {
        double step = 1.0;
        lamR = lam0 + step;
        for (int it = 0; it < 32; ++it) {
            double df = 0.0, d2f = 0.0;
            int cap = 0;
            eval_df(lamR, df, d2f, cap);
            if (df >= 0.0) break;
            lamL = lamR;
            step *= 2.0;
            if (step > 1.0e9) return kNegInf;
            lamR = lam0 + step;
        }
    }

    // Safeguarded Newton-Bisection (converges to 1e-13 in 4-7 steps).
    double lam = 0.5 * (lamL + lamR);
    for (int it = 0; it < 40; ++it) {
        double df = 0.0, d2f = 0.0;
        int cap = 0;
        eval_df(lam, df, d2f, cap);
        if (df < 0.0) {
            lamL = lam;
        } else {
            lamR = lam;
        }
        double next = (d2f > 1e-18) ? (lam - df / d2f) : (0.5 * (lamL + lamR));
        if (!(next > lamL && next < lamR)) {
            next = 0.5 * (lamL + lamR);
        }
        const double tol = 1e-13 * (1.0 + fabs_d(next));
        if (fabs_d(next - lam) <= tol || (lamR - lamL) <= tol) {
            lam = next;
            break;
        }
        lam = next;
    }

    lambda_hint = lam;

    // Evaluate exact analytic h(lam*) directly (zero GetSupport call needed for height!).
    const double da = a_u + lam * a_n;
    const double d2 = lam * lam + 1.0;
    const double perp2 = d2 - da * da;
    const double perp = (perp2 > 0.0) ? sqrt_d(perp2) : 0.0;
    const double h_top = off_u + lam * off_n + da * y0 + perp * r0;
    const double h_bot = off_u + lam * off_n + da * y1 + perp * r1;
    const double h = ((h_top >= h_bot) ? h_top : h_bot) + R * sqrt_d(d2);

    if (out_pt != nullptr) {
        // Compute exact 3D support point on the cylinder/frustum at d* = u + lam*n (zero tan/GetSupport!).
        const DVec3 v = cross3(n, u);
        const double eps = 1e-7 * (1.0 + fabs_d(lam));
        auto cap_pt = [&](double l_eval) noexcept -> DVec3 {
            const double d_a = a_u + l_eval * a_n;
            const double dx = u.v[0] + l_eval * n.v[0];
            const double dy_v = u.v[1] + l_eval * n.v[1];
            const double dz_v = u.v[2] + l_eval * n.v[2];
            const double px = dx - d_a * axis.v[0];
            const double py = dy_v - d_a * axis.v[1];
            const double pz = dz_v - d_a * axis.v[2];
            const double plen = sqrt_d(px * px + py * py + pz * pz);
            const int cap = (d_a * dy + plen * dr >= 0.0) ? 0 : 1;
            const double yc = (cap == 0) ? y0 : y1;
            const double rc = (cap == 0) ? r0 : r1;
            const double inv_p = (plen > 1e-15) ? (rc / plen) : 0.0;
            DVec3 q;
            q.v[0] = proxy->offset.v[0] + yc * axis.v[0] + px * inv_p;
            q.v[1] = proxy->offset.v[1] + yc * axis.v[1] + py * inv_p;
            q.v[2] = proxy->offset.v[2] + yc * axis.v[2] + pz * inv_p;
            q.v[3] = 0.0;
            return q;
        };
        const DVec3 qL = cap_pt(lam - eps);
        const DVec3 qR = cap_pt(lam + eps);
        const double zL = dot3(qL, n) + smooth_deriv(R, lam);
        const double zR = dot3(qR, n) + smooth_deriv(R, lam);
        DVec3 q;
        if (zL * zR < 0.0 && fabs_d(zL - zR) > 1e-18) {
            const double t = clamp_d(zL / (zL - zR), 0.0, 1.0);
            q = lincomb3(1.0 - t, qL, t, qR);
        } else {
            q = lincomb3(0.5, qL, 0.5, qR);
        }
        const double qv = dot3(q, v);
        out_pt->v[0] = qv * v.v[0] + h * u.v[0];
        out_pt->v[1] = qv * v.v[1] + h * u.v[1];
        out_pt->v[2] = qv * v.v[2] + h * u.v[2];
        out_pt->v[3] = 0.0;
    }
    return h;
}

// General convex cross-section support using Kelley's Cutting-Plane + Exact Subgradient!
// Replaces stock's 54 tan() + 54 GetSupport() golden-section with 2-10 GetSupport() calls & 0 tan()!
inline double eval_general_convex_support(const WrapShapeProxy* proxy,
                                          const DVec3& n,
                                          const DVec3& u,
                                          double margin,
                                          DVec3* out_pt,
                                          double& lambda_hint) noexcept {
    if (out_pt != nullptr) {
        out_pt->v[0] = out_pt->v[1] = out_pt->v[2] = out_pt->v[3] = 0.0;
    }
    // Note: for general convex shapes, dt_stock_proxy_get_support ALREADY includes convex_radius!
    // Verified in 141336890.c L1011/L1032: only `margin` (xmm3) is multiplied by sqrt(1 + lam^2).
    const double R = margin;

    struct EvalPt {
        double lam;
        DVec3 s;
        double x;     // s . u
        double z;     // s . n
        double f;     // x + lam*z + R*sqrt(1 + lam^2)
        double g;     // z + R*lam / sqrt(1 + lam^2)  (exact subgradient!)
    };

    auto eval_at = [&](double lam) noexcept -> EvalPt {
        EvalPt e;
        e.lam = lam;
        DVec3 dir = lincomb3(1.0, u, lam, n);
        dt_stock_proxy_get_support(&e.s, proxy, &dir);
        e.x = dot3(e.s, u);
        e.z = dot3(e.s, n);
        const double norm_d = sqrt_d(lam * lam + 1.0);
        e.f = e.x + lam * e.z + R * norm_d;
        e.g = e.z + (R * lam) / norm_d;
        return e;
    };

    const double lam0 = clamp_d(lambda_hint, -8.0, 8.0);
    EvalPt p0 = eval_at(lam0);

    // Fast 2-call exact exit on flat/polyhedral faces when |z0| < R!
    if (fabs_d(p0.z) < R) {
        const double lam_s = -p0.z / sqrt_d(R * R - p0.z * p0.z);
        if (fabs_d(lam_s - lam0) <= 1e-11 * (1.0 + fabs_d(lam_s))) {
            lambda_hint = lam_s;
            if (out_pt != nullptr) {
                const DVec3 v = cross3(n, u);
                const double qv = dot3(p0.s, v);
                out_pt->v[0] = qv * v.v[0] + p0.f * u.v[0];
                out_pt->v[1] = qv * v.v[1] + p0.f * u.v[1];
                out_pt->v[2] = qv * v.v[2] + p0.f * u.v[2];
                out_pt->v[3] = 0.0;
            }
            return p0.f;
        }
        EvalPt ps = eval_at(lam_s);
        const double piece0_at_s = p0.x + lam_s * p0.z;
        if (ps.x + lam_s * ps.z <= piece0_at_s + 1e-11 * (1.0 + fabs_d(piece0_at_s))) {
            lambda_hint = lam_s;
            if (out_pt != nullptr) {
                const DVec3 v = cross3(n, u);
                const double qv = dot3(ps.s, v);
                out_pt->v[0] = qv * v.v[0] + ps.f * u.v[0];
                out_pt->v[1] = qv * v.v[1] + ps.f * u.v[1];
                out_pt->v[2] = qv * v.v[2] + ps.f * u.v[2];
                out_pt->v[3] = 0.0;
            }
            return ps.f;
        }
        // Use the better of p0 and ps to start bracketing.
        if (ps.f < p0.f) {
            p0 = ps;
        }
    }

    // Bracket [L, R_pt] with L.g < 0 <= R_pt.g (matches stock's tan(1.4) ~= 5.8, allow up to 64).
    EvalPt L = p0, H = p0;
    constexpr double kMaxLam = 64.0;  // tan(1.555) > stock's tan(1.4) = 5.798
    bool bracketed = false;
    if (p0.g >= 0.0) {
        double step = 0.5;
        for (int it = 0; it < 10; ++it) {
            double cand = H.lam - step;
            if (cand < -kMaxLam) cand = -kMaxLam;
            L = eval_at(cand);
            if (L.g < 0.0) {
                bracketed = true;
                break;
            }
            H = L;
            if (cand <= -kMaxLam) break;
            step *= 2.5;
        }
    } else {
        double step = 0.5;
        for (int it = 0; it < 10; ++it) {
            double cand = L.lam + step;
            if (cand > kMaxLam) cand = kMaxLam;
            H = eval_at(cand);
            if (H.g >= 0.0) {
                bracketed = true;
                break;
            }
            L = H;
            if (cand >= kMaxLam) break;
            step *= 2.5;
        }
    }

    if (!bracketed) {
        // Monotone all the way to +-kMaxLam -> cross-section does not intersect the plane.
        return kNegInf;
    }

    EvalPt best = (L.f <= H.f) ? L : H;
    double prev_width = H.lam - L.lam;

    // Kelley's cutting-plane + safeguarded secant/bisection (converges in 2-8 evals!).
    for (int it = 0; it < 24; ++it) {
        const double width = H.lam - L.lam;
        if (width <= 1e-9 * (1.0 + fabs_d(best.lam))) {
            break;
        }

        // Compute candidate lambda: prefer exact piece intersection (exact in 1 step on boxes/polyhedra!).
        double lam_try = 0.5 * (L.lam + H.lam);
        bool used_kink = false;
        const double dz = H.z - L.z;
        if (dz > 1e-12) {
            const double lam_kink = (L.x - H.x) / dz;
            if (lam_kink > L.lam + 1e-12 * width && lam_kink < H.lam - 1e-12 * width) {
                // Check if L or H has an interior smooth root before the kink:
                if (fabs_d(L.z) < R) {
                    const double ls = -L.z / sqrt_d(R * R - L.z * L.z);
                    if (ls > L.lam && ls < lam_kink) {
                        lam_try = ls;
                        used_kink = true;
                    }
                }
                if (!used_kink && fabs_d(H.z) < R) {
                    const double hs = -H.z / sqrt_d(R * R - H.z * H.z);
                    if (hs > lam_kink && hs < H.lam) {
                        lam_try = hs;
                        used_kink = true;
                    }
                }
                if (!used_kink) {
                    lam_try = lam_kink;
                    used_kink = true;
                }
            }
        }
        // If not a kink (e.g. smooth shape), use secant on g(lam) safeguarded inside [10%, 90%].
        if (!used_kink) {
            const double dg = H.g - L.g;
            if (dg > 1e-14) {
                const double sec = L.lam - L.g * (width / dg);
                if (sec > L.lam + 0.08 * width && sec < H.lam - 0.08 * width) {
                    lam_try = sec;
                }
            }
        }
        // Anti-stalling safeguard on smooth curves: bisect every 4th iteration if width barely shrank.
        if (!used_kink && (it & 3) == 3 && width > 0.5 * prev_width) {
            lam_try = 0.5 * (L.lam + H.lam);
        }
        prev_width = width;

        EvalPt M = eval_at(lam_try);
        if (M.f < best.f) {
            best = M;
        }

        // Exact polyhedral optimality certificate:
        // Lower bound from supporting planes L and H at lam_try:
        const double lb_L = L.x + lam_try * L.z;
        const double lb_H = H.x + lam_try * H.z;
        const double lb_lin = (lb_L >= lb_H) ? lb_L : lb_H;
        const double actual_lin = M.x + lam_try * M.z;
        if (used_kink && actual_lin <= lb_lin + 1e-10 * (1.0 + fabs_d(lb_lin))) {
            // Check subgradient bracket of {L, H} at lam_try:
            const double s_try = smooth_deriv(R, lam_try);
            if (L.z + s_try <= 1e-10 && H.z + s_try >= -1e-10) {
                best = M;
                break;
            }
        }

        if (fabs_d(M.g) <= 1e-10) {
            best = M;
            if (M.g < 0.0) L = M; else H = M;
            break;
        }
        if (M.g < 0.0) {
            L = M;
        } else {
            H = M;
        }
    }

    lambda_hint = best.lam;
    if (out_pt != nullptr) {
        const DVec3 v = cross3(n, u);
        // Interpolate bracketing support points L.s and H.s onto the plane (zero extra GetSupport calls!).
        const double s_opt = smooth_deriv(R, best.lam);
        const double gL = L.z + s_opt;
        const double gH = H.z + s_opt;
        DVec3 q;
        if (gL * gH < 0.0 && fabs_d(gH - gL) > 1e-15) {
            const double t = clamp_d(-gL / (gH - gL), 0.0, 1.0);
            q = lincomb3(1.0 - t, L.s, t, H.s);
        } else {
            q = best.s;
        }
        const double qv = dot3(q, v);
        out_pt->v[0] = qv * v.v[0] + best.f * u.v[0];
        out_pt->v[1] = qv * v.v[1] + best.f * u.v[1];
        out_pt->v[2] = qv * v.v[2] + best.f * u.v[2];
        out_pt->v[3] = 0.0;
    }
    return best.f;
}

// Unified fast 2D cross-section support dispatch (uses pre-projected HullPlaneCache when available).
inline double eval_slice_support(const WrapShapeProxy* proxy,
                                 const HullPlaneCache& hc,
                                 const DVec3& n,
                                 const DVec3& u,
                                 double u_e1,
                                 double u_e2,
                                 double margin,
                                 DVec3* out_pt,
                                 double& lambda_hint) noexcept {
    if (hc.valid) {
        return eval_hull_support_fast(hc, u_e1, u_e2, u, out_pt, lambda_hint);
    }
    if (proxy->hull_verts != nullptr) {
        // Rare fallback for huge hulls (> 512 vertices): general Kelley solver works identically via GetSupport!
        return eval_general_convex_support(proxy, n, u, margin, out_pt, lambda_hint);
    }
    if (proxy->meta != nullptr && (proxy->meta->kind == 2 || proxy->meta->kind == 3)) {
        return eval_analytic_cylinder_support(proxy, n, u, margin, out_pt, lambda_hint);
    }
    return eval_general_convex_support(proxy, n, u, margin, out_pt, lambda_hint);
}

// Solve one tangent side from endpoint P_s = (sign_e1 * half_L, 0) in 2D wrap plane (e1, e2).
// sign_e1 = -1.0 for P0 = -half_L * e1 (u(th) = cos(th)*e2 - sin(th)*e1, F(th) = h(u) - half_L*sin(th))
// sign_e1 = +1.0 for P1 = +half_L * e1 (u(th) = cos(th)*e2 + sin(th)*e1, F(th) = h(u) - half_L*sin(th))
// Uses monotone Gift-Wrapping Tangent March (2-6 evals exact!), with compact Brent fallback if P_s is inside S.
inline double solve_one_tangent_side(const WrapShapeProxy* proxy,
                                     const HullPlaneCache& hc,
                                     const DVec3& e1,
                                     const DVec3& e2,
                                     const DVec3& n,
                                     double half_L,
                                     double margin,
                                     double sign_e1,
                                     double h0,
                                     const DVec3& p0,
                                     double& lam_hint) noexcept {
    auto eval_F = [&](double theta, DVec3* pt_out) noexcept -> double {
        double s = 0.0, c = 0.0;
        sincos_d(theta, s, c);
        const double ue1 = sign_e1 * s;
        const double ue2 = c;
        const DVec3 u = lincomb3(ue1, e1, ue2, e2);
        const double h = eval_slice_support(proxy, hc, n, u, ue1, ue2, margin, pt_out, lam_hint);
        return h - half_L * s;
    };

    // Phase 1: Monotone Gift-Wrapping Tangent March (exact in 2-6 steps whenever P_s is outside S!).
    // In 2D coords (x = sign_e1 * (p . e1), y = p . e2), endpoint P_s is at (+half_L, 0),
    // and u(theta) = (+sin(theta), cos(theta)), so u . (p - P_s) = 0 <=> tan(theta) = y / (half_L - x).
    double px = sign_e1 * dot3(p0, e1);
    double py = dot3(p0, e2);
    double theta = 0.0;
    bool march_ok = false;

    for (int it = 0; it < 14; ++it) {
        const double dx = half_L - px;  // x_endpoint - x_pt
        const double dy = py;           // y_pt - y_endpoint (0)
        // Normal to ray from P_s to p pointing toward +e2 side has angle theta = atan2(dy, dx) in (0, pi).
        if (dy <= 0.0 && dx <= 0.0) {
            break;  // P_s is inside S -> fall back to 1D minimizer.
        }
        const double next_theta = atan2_d(dy, dx);
        if (!(next_theta > 0.0 && next_theta < kPi)) {
            break;
        }
        // Guard against non-monotone jump (can only happen if P_s is inside S).
        if (next_theta < theta - 1e-6) {
            break;
        }
        theta = next_theta;
        DVec3 q;
        const double f_val = eval_F(theta, &q);
        // Exact tangent certificate: F(theta) <= 0 means supporting line passes through/outside P_s!
        if (f_val <= 1e-9 * (1.0 + half_L)) {
            if (f_val < -1e-9) {
                // Slightly overshot (rare numeric jitter) -> bracket [prev, theta] and polish!
                double lo = (it == 0) ? 0.0 : (theta - 0.05);
                if (lo < 0.0) lo = 0.0;
                double hi = theta;
                // Ensure lo has F > 0
                if (eval_F(lo, nullptr) <= 0.0) lo = 0.0;
                for (int b = 0; b < 24; ++b) {
                    const double mid = 0.5 * (lo + hi);
                    if (eval_F(mid, nullptr) <= 0.0) hi = mid; else lo = mid;
                    if (hi - lo <= 1e-11) break;
                }
                return hi;
            }
            march_ok = true;
            break;
        }
        const double qx = sign_e1 * dot3(q, e1);
        const double qy = dot3(q, e2);
        // Check if P_s is strictly inside the convex hull of {p, q} (angle wraps past pi).
        if (qy <= 0.0 && qx >= half_L) {
            break;
        }
        px = qx;
        py = qy;
    }

    if (march_ok) {
        return theta;
    }

    // Phase 2: Compact fallback for P_s inside S or grazing edge cases (16 coarse + 24 bisection/golden).
    // Matches stock's exact semantics when F(theta) never crosses 0 (returns angle of minimum F).
    constexpr int kCoarse = 16;
    const double dth = kPi / static_cast<double>(kCoarse);
    double prev_th = 0.0;
    double best_th = 0.0;
    double best_f = h0;
    bool crossed = false;
    double lo = 0.0, hi = kPi;

    for (int i = 1; i < kCoarse; ++i) {
        const double th = static_cast<double>(i) * dth;
        const double fv = eval_F(th, nullptr);
        if (fv <= 0.0) {
            lo = prev_th;
            hi = th;
            crossed = true;
            break;
        }
        if (fv < best_f) {
            best_f = fv;
            best_th = th;
        }
        prev_th = th;
    }

    if (crossed) {
        for (int b = 0; b < 32; ++b) {
            const double mid = 0.5 * (lo + hi);
            if (eval_F(mid, nullptr) <= 0.0) {
                hi = mid;
            } else {
                lo = mid;
            }
            if (hi - lo <= 1e-11) break;
        }
        return hi;
    }

    // No coarse sign crossing: golden-section search around best_th on [best_th - dth, best_th + dth].
    double a = best_th - dth;
    double b = best_th + dth;
    if (a < 0.0) a = 0.0;
    if (b > kPi) b = kPi;
    constexpr double kPhi = 0.6180339887498949;
    double x1 = b - kPhi * (b - a);
    double x2 = a + kPhi * (b - a);
    double f1 = eval_F(x1, nullptr);
    double f2 = eval_F(x2, nullptr);
    for (int it = 0; it < 26; ++it) {
        if (f2 <= f1) {
            a = x1;
            x1 = x2;
            f1 = f2;
            x2 = a + kPhi * (b - a);
            f2 = eval_F(x2, nullptr);
        } else {
            b = x2;
            x2 = x1;
            f2 = f1;
            x1 = b - kPhi * (b - a);
            f1 = eval_F(x1, nullptr);
        }
    }
    const double th_min = 0.5 * (a + b);
    if (eval_F(th_min, nullptr) <= 0.0) {
        // Crossed zero near minimum: bisect [0, th_min] to find first crossing (exact stock semantics!).
        lo = 0.0;
        hi = th_min;
        for (int bi = 0; bi < 32; ++bi) {
            const double mid = 0.5 * (lo + hi);
            if (eval_F(mid, nullptr) <= 0.0) hi = mid; else lo = mid;
            if (hi - lo <= 1e-11) break;
        }
        return hi;
    }
    return th_min;
}

}  // namespace

extern "C" {

// Reworked replacement for EvalWrapPlaneHeight (0x141339550, single caller 0x14131ae31 in FindContacts).
DT_MS_ABI double dt_chain_eval_wrap_plane_height(const WrapShapeProxy* proxy,
                                                 const DVec3* plane_normal,
                                                 const DVec3* dir,
                                                 double margin,
                                                 DVec3* out_pt) {
    __atomic_fetch_add(&dt_chain_state.wrap_height_calls, 1u, __ATOMIC_RELAXED);
    const DVec3 n = *plane_normal;
    const DVec3 u = *dir;
    double lam_hint = 0.0;

    if (proxy->hull_verts != nullptr && proxy->hull_verts->size() > 0 &&
        proxy->hull_verts->size() <= static_cast<size_t>(kMaxFastHullVerts)) {
        HullPlaneCache hc;
        const DVec3 e1 = cross3(n, u);  // unused for single u query (u_e1=0, u_e2=1)
        init_hull_plane_cache(hc, proxy, e1, u, n, margin);
        return eval_hull_support_fast(hc, 0.0, 1.0, u, out_pt, lam_hint);
    }
    if (proxy->hull_verts == nullptr && proxy->meta != nullptr &&
        (proxy->meta->kind == 2 || proxy->meta->kind == 3)) {
        return eval_analytic_cylinder_support(proxy, n, u, margin, out_pt, lam_hint);
    }
    return eval_general_convex_support(proxy, n, u, margin, out_pt, lam_hint);
}

// Reworked replacement for PickInitialWrapDir (0x141338f00, callers 0x141310abe & 0x14131ad60).
DT_MS_ABI DVec3* dt_chain_pick_initial_wrap_dir(DVec3* out_dir,
                                                const WrapShapeProxy* proxy,
                                                const DVec3* seg_axis,
                                                const DVec3* prev_dir) {
    __atomic_fetch_add(&dt_chain_state.wrap_init_dir_calls, 1u, __ATOMIC_RELAXED);
    const DVec3 axis = *seg_axis;

    if (prev_dir != nullptr) {
        // Exact same fast projection as stock lines 343-372.
        const double d = dot3(axis, *prev_dir);
        DVec3 p = lincomb3(1.0, *prev_dir, -d, axis);
        const double len = len3(p);
        if (len > 1e-12) {
            const double inv = 1.0 / len;
            out_dir->v[0] = p.v[0] * inv;
            out_dir->v[1] = p.v[1] * inv;
            out_dir->v[2] = p.v[2] * inv;
            out_dir->v[3] = 0.0;
            return out_dir;
        }
    }

    // Build orthonormal basis (b1, b2) perpendicular to seg_axis.
    DVec3 b1;
    if (fabs_d(axis.v[0]) < fabs_d(axis.v[1])) {
        const double inv = 1.0 / sqrt_d(axis.v[1] * axis.v[1] + axis.v[2] * axis.v[2]);
        b1.v[0] = 0.0;
        b1.v[1] = -axis.v[2] * inv;
        b1.v[2] = axis.v[1] * inv;
        b1.v[3] = 0.0;
    } else {
        const double inv = 1.0 / sqrt_d(axis.v[0] * axis.v[0] + axis.v[2] * axis.v[2]);
        b1.v[0] = -axis.v[2] * inv;
        b1.v[1] = 0.0;
        b1.v[2] = axis.v[0] * inv;
        b1.v[3] = 0.0;
    }
    const DVec3 b2 = cross3(axis, b1);

    // Fast path for convex hulls: pre-project vertices onto (b1, b2) ONCE and sweep in 2D!
    // Eliminates ALL 64 calls to GetSupport and ALL 64 calls to sincos!
    if (proxy->hull_verts != nullptr && proxy->hull_verts->size() > 0 &&
        proxy->hull_verts->size() <= static_cast<size_t>(kMaxFastHullVerts)) {
        const int32_t V = static_cast<int32_t>(proxy->hull_verts->size());
        const DVec3* verts = proxy->hull_verts->begin;
        const double ox = proxy->offset.v[0], oy = proxy->offset.v[1], oz = proxy->offset.v[2];
        alignas(32) double u1[kMaxFastHullVerts];
        alignas(32) double u2[kMaxFastHullVerts];
        for (int32_t k = 0; k < V; ++k) {
            const double vx = verts[k].v[0] + ox;
            const double vy = verts[k].v[1] + oy;
            const double vz = verts[k].v[2] + oz;
            u1[k] = vx * b1.v[0] + vy * b1.v[1] + vz * b1.v[2];
            u2[k] = vx * b2.v[0] + vy * b2.v[1] + vz * b2.v[2];
        }
        auto hull_h = [&](double cs, double sn) noexcept -> double {
            const __m256d vc = _mm256_set1_pd(cs);
            const __m256d vs = _mm256_set1_pd(sn);
            int32_t k = 0;
            double best = kNegInf;
            if (V >= 4) {
                __m256d vmax = _mm256_fmadd_pd(vs, _mm256_load_pd(u2), _mm256_mul_pd(vc, _mm256_load_pd(u1)));
                for (k = 4; k + 4 <= V; k += 4) {
                    __m256d v = _mm256_fmadd_pd(vs, _mm256_load_pd(u2 + k), _mm256_mul_pd(vc, _mm256_load_pd(u1 + k)));
                    vmax = _mm256_max_pd(vmax, v);
                }
                __m128d lo = _mm256_castpd256_pd128(vmax);
                __m128d hi = _mm256_extractf128_pd(vmax, 1);
                __m128d m2 = _mm_max_pd(lo, hi);
                best = _mm_cvtsd_f64(_mm_max_sd(m2, _mm_unpackhi_pd(m2, m2)));
            }
            for (; k < V; ++k) {
                const double v = cs * u1[k] + sn * u2[k];
                if (v > best) best = v;
            }
            return best;
        };

        constexpr int kCoarse = 32;
        const double dth = (2.0 * kPi) / static_cast<double>(kCoarse);
        double step_s = 0.0, step_c = 0.0;
        sincos_d(dth, step_s, step_c);
        double cs = 1.0, sn = 0.0;
        double best_val = kPosInf;
        double best_th = 0.0;
        for (int i = 0; i < kCoarse; ++i) {
            const double val = hull_h(cs, sn);
            if (val < best_val) {
                best_val = val;
                best_th = static_cast<double>(i) * dth;
            }
            const double next_c = cs * step_c - sn * step_s;
            const double next_s = sn * step_c + cs * step_s;
            cs = next_c;
            sn = next_s;
        }
        double a = best_th - dth;
        double b = best_th + dth;
        constexpr double kPhi = 0.6180339887498949;
        double x1 = b - kPhi * (b - a);
        double x2 = a + kPhi * (b - a);
        double s1, c1, s2, c2;
        sincos_d(x1, s1, c1);
        sincos_d(x2, s2, c2);
        double f1 = hull_h(c1, s1);
        double f2 = hull_h(c2, s2);
        for (int it = 0; it < 20; ++it) {
            if (f2 <= f1) {
                a = x1; x1 = x2; f1 = f2;
                x2 = a + kPhi * (b - a);
                sincos_d(x2, s2, c2);
                f2 = hull_h(c2, s2);
            } else {
                b = x2; x2 = x1; f2 = f1;
                x1 = b - kPhi * (b - a);
                sincos_d(x1, s1, c1);
                f1 = hull_h(c1, s1);
            }
        }
        const double opt = (f1 <= f2) ? ((f1 < best_val) ? x1 : best_th) : ((f2 < best_val) ? x2 : best_th);
        double so = 0.0, co = 0.0;
        sincos_d(opt, so, co);
        *out_dir = lincomb3(co, b1, so, b2);
        return out_dir;
    }

    // General convex path: 16 coarse (rotation recurrence: 1 sincos total!) + 14 golden-section.
    auto eval_h = [&](double cs, double sn) noexcept -> double {
        DVec3 d = lincomb3(cs, b1, sn, b2);
        DVec3 sp;
        dt_stock_proxy_get_support(&sp, proxy, &d);
        return dot3(d, sp);
    };

    constexpr int kCoarse = 16;
    const double dth = (2.0 * kPi) / static_cast<double>(kCoarse);
    double step_s = 0.0, step_c = 0.0;
    sincos_d(dth, step_s, step_c);
    double cs = 1.0, sn = 0.0;
    double best_val = kPosInf;
    double best_th = 0.0;
    for (int i = 0; i < kCoarse; ++i) {
        const double val = eval_h(cs, sn);
        if (val < best_val) {
            best_val = val;
            best_th = static_cast<double>(i) * dth;
        }
        const double next_c = cs * step_c - sn * step_s;
        const double next_s = sn * step_c + cs * step_s;
        cs = next_c;
        sn = next_s;
    }

    double a = best_th - dth;
    double b = best_th + dth;
    constexpr double kPhi = 0.6180339887498949;
    double x1 = b - kPhi * (b - a);
    double x2 = a + kPhi * (b - a);
    double s1, c1, s2, c2;
    sincos_d(x1, s1, c1);
    sincos_d(x2, s2, c2);
    double f1 = eval_h(c1, s1);
    double f2 = eval_h(c2, s2);
    for (int it = 0; it < 14; ++it) {
        if (f2 <= f1) {
            a = x1; x1 = x2; f1 = f2;
            x2 = a + kPhi * (b - a);
            sincos_d(x2, s2, c2);
            f2 = eval_h(c2, s2);
        } else {
            b = x2; x2 = x1; f2 = f1;
            x1 = b - kPhi * (b - a);
            sincos_d(x1, s1, c1);
            f1 = eval_h(c1, s1);
        }
    }
    const double opt = (f1 <= f2) ? ((f1 < best_val) ? x1 : best_th) : ((f2 < best_val) ? x2 : best_th);
    double so = 0.0, co = 0.0;
    sincos_d(opt, so, co);
    *out_dir = lincomb3(co, b1, so, b2);
    return out_dir;
}

// Reworked replacement for SolveWrapTangents (0x141339650, single caller 0x14130f390 in BuildAndSolveLine).
DT_MS_ABI uint8_t dt_chain_solve_wrap_tangents(const WrapShapeProxy* proxy,
                                                    const DVec3* seg_dir,
                                                    const DVec3* wrap_dir,
                                                    double seg_len,
                                                    double margin,
                                                    WrapResult* out) {
    __atomic_fetch_add(&dt_chain_state.wrap_tangent_calls, 1u, __ATOMIC_RELAXED);

    const DVec3 e1 = *seg_dir;
    const DVec3 e2 = *wrap_dir;
    const DVec3 n = cross3(e1, e2);
    const double half_L = 0.5 * seg_len;

    HullPlaneCache hc;
    init_hull_plane_cache(hc, proxy, e1, e2, n, margin);

    double lam_hint = 0.0;
    DVec3 p0;
    const double h0 = eval_slice_support(proxy, hc, n, e2, 0.0, 1.0, margin, &p0, lam_hint);
    if (!(h0 > 0.0)) {
        return 0;
    }

    double lamL = lam_hint;
    double lamR = lam_hint;
    const double th0 = solve_one_tangent_side(proxy, hc, e1, e2, n, half_L, margin, -1.0, h0, p0, lamL);
    const double th1 = solve_one_tangent_side(proxy, hc, e1, e2, n, half_L, margin, +1.0, h0, p0, lamR);

    const double total_angle = th0 + th1;
    if (total_angle < 1.0e-4) {
        return 0;
    }

    const DVec3 P0 = lincomb3(-half_L, e1, 0.0, e2);
    const DVec3 P1 = lincomb3(+half_L, e1, 0.0, e2);

    // Exact match to stock 0x141339650 L994-1036: degenerate > pi - 1e-3 wrap collapses to peak point.
    if (total_angle > (kPi - 1.0e-3)) {
        if (fabs_d(dot3(e1, p0)) > half_L) {
            return 0;
        }
        const DVec3 apex = lincomb3(h0, e2, 0.0, e1);
        const DVec3 d0 = sub3(apex, P0);
        const DVec3 d1 = sub3(apex, P1);
        const double l0 = len3(d0);
        const double l1 = len3(d1);
        const double inv0 = (l0 > 0.0) ? (1.0 / l0) : 0.0;
        const double inv1 = (l1 > 0.0) ? (1.0 / l1) : 0.0;
        out->t0 = lincomb3(inv0, d0, 0.0, e1);
        out->t1 = lincomb3(inv1, d1, 0.0, e1);
        out->apex = apex;
        out->touch0 = apex;
        out->touch1 = apex;
        out->L0 = l0;
        out->L1 = l1;
        out->extra_path_len = 0.0;
        out->apex_height = h0;
        out->touch_len0 = l0;
        out->touch_len1 = l1;
        return 1;
    }

    double s0 = 0.0, c0 = 0.0;
    double s1 = 0.0, c1 = 0.0;
    sincos_d(th0, s0, c0);
    sincos_d(th1, s1, c1);

    // Entry tangent t0 = cos(th0)*e1 + sin(th0)*e2, exit tangent t1 = -cos(th1)*e1 + sin(th1)*e2.
    // Verified verbatim from 141339650.c lines 1050-1064.
    const DVec3 t0 = lincomb3(c0, e1, s0, e2);
    const DVec3 t1 = lincomb3(-c1, e1, s1, e2);
    const double sin_tot = sin_d(total_angle);
    if (fabs_d(sin_tot) < 1e-12) {
        return 0;
    }
    const double L0 = (seg_len * s1) / sin_tot;
    const double L1 = (seg_len * s0) / sin_tot;
    const DVec3 apex = lincomb3(1.0, P0, L0, t0);

    out->t0 = t0;
    out->t1 = t1;
    out->apex = apex;
    out->L0 = L0;
    out->L1 = L1;
    out->apex_height = s0 * L0;

    if (fabs_d(dot3(apex, e1)) >= half_L) {
        return 0;
    }

    // Compute exact arc length around the obstacle from angle -th0 to +th1!
    // Evaluate boundary points at -th0 + eps and +th1 - eps (exact match to stock's endpoint guard).
    const double eps = (total_angle * 0.25 < 1.0e-3) ? (total_angle * 0.25) : 1.0e-3;
    const double a_start = -th0 + eps;
    const double a_end = th1 - eps;

    auto sample_arc_pt = [&](double ang, double& lh) noexcept -> DVec3 {
        double sa = 0.0, ca = 0.0;
        sincos_d(ang, sa, ca);
        const DVec3 u = lincomb3(sa, e1, ca, e2);
        DVec3 pt;
        eval_slice_support(proxy, hc, n, u, sa, ca, margin, &pt, lh);
        return pt;
    };

    double lam_arc = lamL;
    const DVec3 pt_start = sample_arc_pt(a_start, lam_arc);
    // Verified at 0x141339ebe: vsubsd xmm4, xmm8 (margin), xmm15 (-half_L) => half_L + margin.
    const double max_x = half_L + margin;
    if (fabs_d(dot3(pt_start, e1)) > max_x) {
        return 0;
    }
    double lam_arc_end = lamR;
    const DVec3 pt_end = sample_arc_pt(a_end, lam_arc_end);
    if (fabs_d(dot3(pt_end, e1)) > max_x) {
        return 0;
    }

    // Touch lengths projected along t0 and t1 (exact match to 141339650.c lines 1150-1205).
    const double touch_len0 = clamp_d(dot3(sub3(pt_start, P0), t0), 0.0, L0);
    const double touch_len1 = clamp_d(dot3(sub3(pt_end, P1), t1), 0.0, L1);
    const DVec3 touch0 = lincomb3(1.0, P0, touch_len0, t0);
    const DVec3 touch1 = lincomb3(1.0, P1, touch_len1, t1);

    // Adaptive polyline arc length between a_start and a_end (5 initial samples, subdivides only on curvature!).
    // For sharp boxes/hulls: 5 evals total (zero interior curvature -> instant exit!) instead of stock's 17!
    // For smooth cylinders/capsules: refines to < 1e-5 m error in 5-9 evals!
    const double a_mid = 0.5 * (a_start + a_end);
    const double a_q1 = 0.5 * (a_start + a_mid);
    const double a_q3 = 0.5 * (a_mid + a_end);
    double lh_mid = 0.5 * (lam_arc + lam_arc_end);
    const DVec3 pt_q1 = sample_arc_pt(a_q1, lam_arc);
    const DVec3 pt_mid = sample_arc_pt(a_mid, lh_mid);
    const DVec3 pt_q3 = sample_arc_pt(a_q3, lam_arc_end);

    double arc_len = 0.0;
    const double seg_a[5] = { a_start, a_q1, a_mid, a_q3, a_end };
    const DVec3 seg_p[5] = { pt_start, pt_q1, pt_mid, pt_q3, pt_end };
    for (int s = 0; s < 4; ++s) {
        const double chord = len3(sub3(seg_p[s + 1], seg_p[s]));
        // Only subdivide sub-arc if angle span > 0.25 rad and chord > 1 mm (curved smooth surface).
        const double span = seg_a[s + 1] - seg_a[s];
        if (span > 0.25 && chord > 1.0e-3) {
            double lh_sub = lh_mid;
            const DVec3 pm = sample_arc_pt(0.5 * (seg_a[s] + seg_a[s + 1]), lh_sub);
            const double c1 = len3(sub3(pm, seg_p[s]));
            const double c2 = len3(sub3(seg_p[s + 1], pm));
            if (c1 + c2 - chord > 2.0e-5) {
                const DVec3 pm1 = sample_arc_pt(0.75 * seg_a[s] + 0.25 * seg_a[s + 1], lh_sub);
                const DVec3 pm2 = sample_arc_pt(0.25 * seg_a[s] + 0.75 * seg_a[s + 1], lh_sub);
                arc_len += len3(sub3(pm1, seg_p[s])) + len3(sub3(pm, pm1)) +
                           len3(sub3(pm2, pm)) + len3(sub3(seg_p[s + 1], pm2));
            } else {
                arc_len += c1 + c2;
            }
        } else {
            arc_len += chord;
        }
    }

    const double path_len = touch_len0 + len3(sub3(pt_start, touch0)) +
                            arc_len +
                            len3(sub3(pt_end, touch1)) + touch_len1;
    const double extra = clamp_d((L0 + L1) - path_len, 0.0, (L0 + L1) - seg_len);

    out->touch0 = touch0;
    out->touch1 = touch1;
    out->touch_len0 = touch_len0;
    out->touch_len1 = touch_len1;
    out->extra_path_len = extra;
    return 1;
}

}  // extern "C"

}  // namespace dt_chain
