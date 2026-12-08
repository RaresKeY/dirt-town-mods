#include "chain_types.h"

#include <immintrin.h>

namespace dt_chain {
namespace {

constexpr double kDblMax = 1.7976931348623157e+308;

inline double sqrt_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
}

inline double fabs_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_andnot_pd(_mm_set_sd(-0.0), _mm_set_sd(x)));
}

inline bool is_valid_pos(double x) noexcept {
    return (x > 0.0) && (x <= kDblMax);
}

inline double hsum256(__m256d v) noexcept {
    __m128d lo = _mm256_castpd256_pd128(v);
    __m128d hi = _mm256_extractf128_pd(v, 1);
    __m128d s = _mm_add_pd(lo, hi);
    return _mm_cvtsd_f64(_mm_add_sd(s, _mm_unpackhi_pd(s, s)));
}

inline void copy_doubles_avx(double* __restrict dst, const double* __restrict src, int32_t n) noexcept {
    int32_t i = 0;
    for (; i + 4 <= n; i += 4) {
        _mm256_storeu_pd(dst + i, _mm256_loadu_pd(src + i));
    }
    for (; i < n; ++i) {
        dst[i] = src[i];
    }
}

inline void zero_doubles_avx(double* __restrict dst, int32_t n) noexcept {
    const __m256d z = _mm256_setzero_pd();
    int32_t i = 0;
    for (; i + 4 <= n; i += 4) {
        _mm256_storeu_pd(dst + i, z);
    }
    for (; i < n; ++i) {
        dst[i] = 0.0;
    }
}

inline int32_t find_first_nz_node_avx(const double* row, int32_t N, int32_t dof_n) noexcept {
    const __m256d z = _mm256_setzero_pd();
    int32_t c = 0;
    for (; c + 4 <= dof_n; c += 4) {
        __m256d v = _mm256_loadu_pd(row + c);
        int mask = _mm256_movemask_pd(_mm256_cmp_pd(v, z, _CMP_NEQ_OQ));
        if (mask != 0) {
            int lane = __builtin_ctz(static_cast<unsigned>(mask));
            return (c + lane) / 3;
        }
    }
    for (; c < dof_n; ++c) {
        if (row[c] != 0.0) {
            return c / 3;
        }
    }
    return N;
}

inline void zero_ints_avx(int32_t* __restrict dst, int32_t n) noexcept {
    const __m256i z = _mm256_setzero_si256();
    int32_t i = 0;
    for (; i + 8 <= n; i += 8) {
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), z);
    }
    for (; i < n; ++i) {
        dst[i] = 0;
    }
}

// Scatter one active row's body coupling into B_out (for nodes >= start_node) and/or C_out.
// Uses AVX2 3-wide / 4+2 FMA vectorization instead of stock's scalar AddRowToNormalEqs (0x14132b3e0).
inline void scatter_row_bc(const StructuredSystem* sys,
                           int32_t r,
                           int32_t start_node,
                           double* __restrict B_out,
                           double* __restrict C_out) noexcept {
    const int32_t p0 = sys->desc.row_body_ptr.begin[r];
    const int32_t p1 = sys->desc.row_body_ptr.begin[r + 1];
    if (p0 >= p1) {
        return;
    }
    const double w = sys->row_weight.begin[r];
    const int32_t N = sys->N;
    const int32_t dof_n = sys->dof_n;
    const int32_t dof_b = sys->dof_b;
    const int32_t* b_idx = sys->desc.row_body_idx.begin;
    const double* b_jac = sys->desc.row_body_jac.begin;

    if (B_out != nullptr) {
        const int32_t i = sys->desc.row_node.begin[r];
        const double* nmass = sys->node_mass.begin;
        if (i >= start_node && i < N && nmass[i] > 0.0) {
            const double* j0 = sys->desc.row_J0.begin + static_cast<size_t>(r) * 3;
            const double j0x = j0[0];
            const double j0y = j0[1];
            const double j0z = j0[2];
            if (j0x != 0.0 || j0y != 0.0 || j0z != 0.0) {
                const size_t col = static_cast<size_t>(i) * 3;
                const __m128d vj01 = _mm_set_pd(j0y, j0x);
                for (int32_t p = p0; p < p1; ++p) {
                    const int32_t base_k = b_idx[p] * 6;
                    const double* jb = b_jac + static_cast<size_t>(p) * 6;
                    for (int32_t a = 0; a < 6; ++a) {
                        const double s = w * jb[a];
                        if (s == 0.0) continue;
                        double* dst = B_out + static_cast<size_t>(base_k + a) * dof_n + col;
                        _mm_storeu_pd(dst, _mm_fmadd_pd(_mm_set1_pd(s), vj01, _mm_loadu_pd(dst)));
                        dst[2] += s * j0z;
                    }
                }
            }
        }
        const int32_t i1 = i + 1;
        if (i1 < N && i1 >= start_node && nmass[i1] > 0.0) {
            const double* j1 = sys->desc.row_J1.begin + static_cast<size_t>(r) * 3;
            const double j1x = j1[0];
            const double j1y = j1[1];
            const double j1z = j1[2];
            if (j1x != 0.0 || j1y != 0.0 || j1z != 0.0) {
                const size_t col = static_cast<size_t>(i1) * 3;
                const __m128d vj01 = _mm_set_pd(j1y, j1x);
                for (int32_t p = p0; p < p1; ++p) {
                    const int32_t base_k = b_idx[p] * 6;
                    const double* jb = b_jac + static_cast<size_t>(p) * 6;
                    for (int32_t a = 0; a < 6; ++a) {
                        const double s = w * jb[a];
                        if (s == 0.0) continue;
                        double* dst = B_out + static_cast<size_t>(base_k + a) * dof_n + col;
                        _mm_storeu_pd(dst, _mm_fmadd_pd(_mm_set1_pd(s), vj01, _mm_loadu_pd(dst)));
                        dst[2] += s * j1z;
                    }
                }
            }
        }
    }

    if (C_out != nullptr) {
        for (int32_t pu = p0; pu < p1; ++pu) {
            const int32_t bu = b_idx[pu] * 6;
            const double* ju = b_jac + static_cast<size_t>(pu) * 6;
            for (int32_t pv = p0; pv < p1; ++pv) {
                const int32_t bv = b_idx[pv] * 6;
                const double* jv = b_jac + static_cast<size_t>(pv) * 6;
                const __m256d jv03 = _mm256_loadu_pd(jv);
                const __m128d jv45 = _mm_loadu_pd(jv + 4);
                for (int32_t a = 0; a < 6; ++a) {
                    const double s = w * ju[a];
                    if (s == 0.0) continue;
                    double* row = C_out + static_cast<size_t>(bu + a) * dof_b + bv;
                    const __m256d vs4 = _mm256_set1_pd(s);
                    _mm256_storeu_pd(row, _mm256_fmadd_pd(vs4, jv03, _mm256_loadu_pd(row)));
                    const __m128d vs2 = _mm256_castpd256_pd128(vs4);
                    _mm_storeu_pd(row + 4, _mm_fmadd_pd(vs2, jv45, _mm_loadu_pd(row + 4)));
                }
            }
        }
    }
}

// 4-body-DOF AVX2+FMA forward transform: W[k..k+3, i] = L^{-1} B_active[k..k+3, i].
// Uses precomputed reciprocals stored in L_diag[i][1, 2, 5] (zero vdivsd).
inline void forward_transform_W_4rows(const double* __restrict L_diag,
                                      const double* __restrict L_sub,
                                      double* __restrict W,
                                      int32_t dof_n,
                                      int32_t N,
                                      int32_t k0,
                                      int32_t i_begin) noexcept {
    double* r0 = W + static_cast<size_t>(k0 + 0) * dof_n;
    double* r1 = W + static_cast<size_t>(k0 + 1) * dof_n;
    double* r2 = W + static_cast<size_t>(k0 + 2) * dof_n;
    double* r3 = W + static_cast<size_t>(k0 + 3) * dof_n;

    __m256d p0 = _mm256_setzero_pd();
    __m256d p1 = _mm256_setzero_pd();
    __m256d p2 = _mm256_setzero_pd();
    if (i_begin > 0) {
        const size_t pc = static_cast<size_t>(i_begin - 1) * 3;
        p0 = _mm256_set_pd(r3[pc + 0], r2[pc + 0], r1[pc + 0], r0[pc + 0]);
        p1 = _mm256_set_pd(r3[pc + 1], r2[pc + 1], r1[pc + 1], r0[pc + 1]);
        p2 = _mm256_set_pd(r3[pc + 2], r2[pc + 2], r1[pc + 2], r0[pc + 2]);
    }

    for (int32_t i = i_begin; i < N; ++i) {
        const size_t c = static_cast<size_t>(i) * 3;
        __m256d x0 = _mm256_set_pd(r3[c + 0], r2[c + 0], r1[c + 0], r0[c + 0]);
        __m256d x1 = _mm256_set_pd(r3[c + 1], r2[c + 1], r1[c + 1], r0[c + 1]);
        __m256d x2 = _mm256_set_pd(r3[c + 2], r2[c + 2], r1[c + 2], r0[c + 2]);

        if (i > 0) {
            const double* ls = L_sub + static_cast<size_t>(i - 1) * 9;
            x0 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[0]), p0, x0);
            x0 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[1]), p1, x0);
            x0 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[2]), p2, x0);

            x1 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[3]), p0, x1);
            x1 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[4]), p1, x1);
            x1 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[5]), p2, x1);

            x2 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[6]), p0, x2);
            x2 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[7]), p1, x2);
            x2 = _mm256_fnmadd_pd(_mm256_set1_pd(ls[8]), p2, x2);
        }

        const double* ld = L_diag + static_cast<size_t>(i) * 9;
        // ld[1]=1/L00, ld[2]=1/L11, ld[5]=1/L22, ld[3]=L10, ld[6]=L20, ld[7]=L21.
        x0 = _mm256_mul_pd(x0, _mm256_set1_pd(ld[1]));
        x1 = _mm256_mul_pd(_mm256_fnmadd_pd(_mm256_set1_pd(ld[3]), x0, x1), _mm256_set1_pd(ld[2]));
        x2 = _mm256_fnmadd_pd(_mm256_set1_pd(ld[6]), x0, x2);
        x2 = _mm256_mul_pd(_mm256_fnmadd_pd(_mm256_set1_pd(ld[7]), x1, x2), _mm256_set1_pd(ld[5]));

        alignas(32) double t0[4], t1[4], t2[4];
        _mm256_store_pd(t0, x0);
        _mm256_store_pd(t1, x1);
        _mm256_store_pd(t2, x2);
        r0[c + 0] = t0[0]; r0[c + 1] = t1[0]; r0[c + 2] = t2[0];
        r1[c + 0] = t0[1]; r1[c + 1] = t1[1]; r1[c + 2] = t2[1];
        r2[c + 0] = t0[2]; r2[c + 1] = t1[2]; r2[c + 2] = t2[2];
        r3[c + 0] = t0[3]; r3[c + 1] = t1[3]; r3[c + 2] = t2[3];

        p0 = x0;
        p1 = x1;
        p2 = x2;
    }
}

inline void forward_transform_1row(const double* __restrict L_diag,
                                   const double* __restrict L_sub,
                                   double* __restrict row,
                                   int32_t N,
                                   int32_t i_begin) noexcept {
    double p0 = 0.0, p1 = 0.0, p2 = 0.0;
    if (i_begin > 0) {
        const size_t pc = static_cast<size_t>(i_begin - 1) * 3;
        p0 = row[pc + 0];
        p1 = row[pc + 1];
        p2 = row[pc + 2];
    }
    for (int32_t i = i_begin; i < N; ++i) {
        const size_t c = static_cast<size_t>(i) * 3;
        double x0 = row[c + 0];
        double x1 = row[c + 1];
        double x2 = row[c + 2];
        if (i > 0) {
            const double* ls = L_sub + static_cast<size_t>(i - 1) * 9;
            x0 -= ls[0] * p0 + ls[1] * p1 + ls[2] * p2;
            x1 -= ls[3] * p0 + ls[4] * p1 + ls[5] * p2;
            x2 -= ls[6] * p0 + ls[7] * p1 + ls[8] * p2;
        }
        const double* ld = L_diag + static_cast<size_t>(i) * 9;
        x0 *= ld[1];
        x1 = (x1 - ld[3] * x0) * ld[2];
        x2 = (x2 - ld[6] * x0 - ld[7] * x1) * ld[5];
        row[c + 0] = x0;
        row[c + 1] = x1;
        row[c + 2] = x2;
        p0 = x0;
        p1 = x1;
        p2 = x2;
    }
}

inline double dot_range_avx(const double* __restrict a,
                            const double* __restrict b,
                            int32_t k0,
                            int32_t k1) noexcept {
    __m256d acc0 = _mm256_setzero_pd();
    __m256d acc1 = _mm256_setzero_pd();
    int32_t k = k0;
    for (; k + 8 <= k1; k += 8) {
        acc0 = _mm256_fmadd_pd(_mm256_loadu_pd(a + k), _mm256_loadu_pd(b + k), acc0);
        acc1 = _mm256_fmadd_pd(_mm256_loadu_pd(a + k + 4), _mm256_loadu_pd(b + k + 4), acc1);
    }
    acc0 = _mm256_add_pd(acc0, acc1);
    for (; k + 4 <= k1; k += 4) {
        acc0 = _mm256_fmadd_pd(_mm256_loadu_pd(a + k), _mm256_loadu_pd(b + k), acc0);
    }
    double sum = hsum256(acc0);
    for (; k < k1; ++k) {
        sum += a[k] * b[k];
    }
    return sum;
}

// Register-blocked 4x3 AVX2+FMA microkernel computing 12 dot products in parallel:
//   out[r*3 + c] = dot(W[r0+r, k0:k1], W[c0+c, k0:k1]) for r in 0..3, c in 0..2.
// Keeps all 12 accumulators in YMM registers across the entire k range, reducing ONCE at the end.
inline void syrk_4x3_kernel(const double* __restrict W,
                            int32_t dof_n,
                            int32_t r0,
                            int32_t c0,
                            int32_t k0,
                            int32_t k1,
                            double out[12]) noexcept {
    const double* pr0 = W + static_cast<size_t>(r0 + 0) * dof_n;
    const double* pr1 = W + static_cast<size_t>(r0 + 1) * dof_n;
    const double* pr2 = W + static_cast<size_t>(r0 + 2) * dof_n;
    const double* pr3 = W + static_cast<size_t>(r0 + 3) * dof_n;
    const double* pc0 = W + static_cast<size_t>(c0 + 0) * dof_n;
    const double* pc1 = W + static_cast<size_t>(c0 + 1) * dof_n;
    const double* pc2 = W + static_cast<size_t>(c0 + 2) * dof_n;

    __m256d a00 = _mm256_setzero_pd(), a01 = _mm256_setzero_pd(), a02 = _mm256_setzero_pd();
    __m256d a10 = _mm256_setzero_pd(), a11 = _mm256_setzero_pd(), a12 = _mm256_setzero_pd();
    __m256d a20 = _mm256_setzero_pd(), a21 = _mm256_setzero_pd(), a22 = _mm256_setzero_pd();
    __m256d a30 = _mm256_setzero_pd(), a31 = _mm256_setzero_pd(), a32 = _mm256_setzero_pd();

    int32_t k = k0;
    for (; k + 4 <= k1; k += 4) {
        const __m256d vc0 = _mm256_loadu_pd(pc0 + k);
        const __m256d vc1 = _mm256_loadu_pd(pc1 + k);
        const __m256d vc2 = _mm256_loadu_pd(pc2 + k);

        const __m256d vr0 = _mm256_loadu_pd(pr0 + k);
        a00 = _mm256_fmadd_pd(vr0, vc0, a00);
        a01 = _mm256_fmadd_pd(vr0, vc1, a01);
        a02 = _mm256_fmadd_pd(vr0, vc2, a02);

        const __m256d vr1 = _mm256_loadu_pd(pr1 + k);
        a10 = _mm256_fmadd_pd(vr1, vc0, a10);
        a11 = _mm256_fmadd_pd(vr1, vc1, a11);
        a12 = _mm256_fmadd_pd(vr1, vc2, a12);

        const __m256d vr2 = _mm256_loadu_pd(pr2 + k);
        a20 = _mm256_fmadd_pd(vr2, vc0, a20);
        a21 = _mm256_fmadd_pd(vr2, vc1, a21);
        a22 = _mm256_fmadd_pd(vr2, vc2, a22);

        const __m256d vr3 = _mm256_loadu_pd(pr3 + k);
        a30 = _mm256_fmadd_pd(vr3, vc0, a30);
        a31 = _mm256_fmadd_pd(vr3, vc1, a31);
        a32 = _mm256_fmadd_pd(vr3, vc2, a32);
    }

    double s00 = hsum256(a00), s01 = hsum256(a01), s02 = hsum256(a02);
    double s10 = hsum256(a10), s11 = hsum256(a11), s12 = hsum256(a12);
    double s20 = hsum256(a20), s21 = hsum256(a21), s22 = hsum256(a22);
    double s30 = hsum256(a30), s31 = hsum256(a31), s32 = hsum256(a32);

    for (; k < k1; ++k) {
        const double c_0 = pc0[k], c_1 = pc1[k], c_2 = pc2[k];
        const double r_0 = pr0[k]; s00 += r_0 * c_0; s01 += r_0 * c_1; s02 += r_0 * c_2;
        const double r_1 = pr1[k]; s10 += r_1 * c_0; s11 += r_1 * c_1; s12 += r_1 * c_2;
        const double r_2 = pr2[k]; s20 += r_2 * c_0; s21 += r_2 * c_1; s22 += r_2 * c_2;
        const double r_3 = pr3[k]; s30 += r_3 * c_0; s31 += r_3 * c_1; s32 += r_3 * c_2;
    }

    out[0] = s00; out[1] = s01; out[2] = s02;
    out[3] = s10; out[4] = s11; out[5] = s12;
    out[6] = s20; out[7] = s21; out[8] = s22;
    out[9] = s30; out[10] = s31; out[11] = s32;
}

inline int32_t upper_tri_idx(int32_t r, int32_t c, int32_t D) noexcept {
    // Row r starts at r*D - r*(r-1)/2; entry (r, c) for c >= r is start + (c - r).
    return r * D - ((r * (r - 1)) >> 1) + (c - r);
}

// Compute upper-triangular Gram matrix G_upper = W[:, col0:col1] * W[:, col0:col1]^T.
inline void compute_chunk_gram_upper(const double* __restrict W,
                                     const int32_t* __restrict first_nz,
                                     int32_t dof_b,
                                     int32_t dof_n,
                                     int32_t col0,
                                     int32_t col1,
                                     double* __restrict G_upper) noexcept {
    const int32_t tri_len = (dof_b * (dof_b + 1)) >> 1;
    if (col0 >= col1) {
        zero_doubles_avx(G_upper, tri_len);
        return;
    }

    int32_t r = 0;
    for (; r + 4 <= dof_b; r += 4) {
        const int32_t fnz_r0 = first_nz[r + 0] * 3;
        const int32_t fnz_r1 = first_nz[r + 1] * 3;
        const int32_t fnz_r2 = first_nz[r + 2] * 3;
        const int32_t fnz_r3 = first_nz[r + 3] * 3;
        int32_t min_fnz_r = fnz_r0;
        if (fnz_r1 < min_fnz_r) min_fnz_r = fnz_r1;
        if (fnz_r2 < min_fnz_r) min_fnz_r = fnz_r2;
        if (fnz_r3 < min_fnz_r) min_fnz_r = fnz_r3;

        if (min_fnz_r >= col1) {
            for (int32_t dr = 0; dr < 4; ++dr) {
                const int32_t rr = r + dr;
                zero_doubles_avx(G_upper + upper_tri_idx(rr, rr, dof_b), dof_b - rr);
            }
            continue;
        }

        // Diagonal 4x4 triangle:
        for (int32_t dr = 0; dr < 4; ++dr) {
            const int32_t rr = r + dr;
            const int32_t fr = first_nz[rr] * 3;
            const double* pr = W + static_cast<size_t>(rr) * dof_n;
            double* out_row = G_upper + upper_tri_idx(rr, rr, dof_b);
            for (int32_t cc = rr; cc < r + 4; ++cc) {
                const int32_t fc = first_nz[cc] * 3;
                int32_t k0 = (fr > fc) ? fr : fc;
                if (k0 < col0) k0 = col0;
                out_row[cc - rr] = (k0 < col1) ? dot_range_avx(pr, W + static_cast<size_t>(cc) * dof_n, k0, col1) : 0.0;
            }
        }

        // Off-diagonal 4x3 register-blocked tiles:
        int32_t c = r + 4;
        for (; c + 3 <= dof_b; c += 3) {
            const int32_t fnz_c0 = first_nz[c + 0] * 3;
            const int32_t fnz_c1 = first_nz[c + 1] * 3;
            const int32_t fnz_c2 = first_nz[c + 2] * 3;
            int32_t min_fnz_c = fnz_c0;
            if (fnz_c1 < min_fnz_c) min_fnz_c = fnz_c1;
            if (fnz_c2 < min_fnz_c) min_fnz_c = fnz_c2;

            int32_t k0 = (min_fnz_r > min_fnz_c) ? min_fnz_r : min_fnz_c;
            if (k0 < col0) k0 = col0;

            double tile[12];
            if (k0 < col1) {
                syrk_4x3_kernel(W, dof_n, r, c, k0, col1, tile);
            } else {
                for (int t = 0; t < 12; ++t) tile[t] = 0.0;
            }
            for (int32_t dr = 0; dr < 4; ++dr) {
                double* dst = G_upper + upper_tri_idx(r + dr, c, dof_b);
                dst[0] = tile[dr * 3 + 0];
                dst[1] = tile[dr * 3 + 1];
                dst[2] = tile[dr * 3 + 2];
            }
        }
        // Remaining 1..2 columns for this 4-row strip:
        for (; c < dof_b; ++c) {
            const int32_t fc = first_nz[c] * 3;
            const double* pc = W + static_cast<size_t>(c) * dof_n;
            for (int32_t dr = 0; dr < 4; ++dr) {
                const int32_t rr = r + dr;
                const int32_t fr = first_nz[rr] * 3;
                int32_t k0 = (fr > fc) ? fr : fc;
                if (k0 < col0) k0 = col0;
                G_upper[upper_tri_idx(rr, c, dof_b)] =
                    (k0 < col1) ? dot_range_avx(W + static_cast<size_t>(rr) * dof_n, pc, k0, col1) : 0.0;
            }
        }
    }

    // Remainder rows (< 4):
    for (; r < dof_b; ++r) {
        const int32_t fr = first_nz[r] * 3;
        const double* pr = W + static_cast<size_t>(r) * dof_n;
        double* out_row = G_upper + upper_tri_idx(r, r, dof_b);
        for (int32_t c = r; c < dof_b; ++c) {
            const int32_t fc = first_nz[c] * 3;
            int32_t k0 = (fr > fc) ? fr : fc;
            if (k0 < col0) k0 = col0;
            out_row[c - r] = (k0 < col1) ? dot_range_avx(pr, W + static_cast<size_t>(c) * dof_n, k0, col1) : 0.0;
        }
    }
}

// Direct fallback SYRK writing directly into symmetric S = C_active - W*W^T (for dof_b > kMaxCachedDof).
inline void compute_schur_direct_avx(const double* __restrict W,
                                     const double* __restrict C_active,
                                     const int32_t* __restrict first_nz,
                                     int32_t dof_b,
                                     int32_t dof_n,
                                     double* __restrict S) noexcept {
    int32_t r = 0;
    for (; r + 4 <= dof_b; r += 4) {
        const int32_t fnz_r0 = first_nz[r + 0] * 3;
        const int32_t fnz_r1 = first_nz[r + 1] * 3;
        const int32_t fnz_r2 = first_nz[r + 2] * 3;
        const int32_t fnz_r3 = first_nz[r + 3] * 3;
        int32_t min_fnz_r = fnz_r0;
        if (fnz_r1 < min_fnz_r) min_fnz_r = fnz_r1;
        if (fnz_r2 < min_fnz_r) min_fnz_r = fnz_r2;
        if (fnz_r3 < min_fnz_r) min_fnz_r = fnz_r3;

        for (int32_t dr = 0; dr < 4; ++dr) {
            const int32_t rr = r + dr;
            const int32_t fr = first_nz[rr] * 3;
            const double* pr = W + static_cast<size_t>(rr) * dof_n;
            for (int32_t cc = rr; cc < r + 4; ++cc) {
                const int32_t fc = first_nz[cc] * 3;
                const int32_t k0 = (fr > fc) ? fr : fc;
                const double g = (k0 < dof_n) ? dot_range_avx(pr, W + static_cast<size_t>(cc) * dof_n, k0, dof_n) : 0.0;
                const double val = C_active[static_cast<size_t>(rr) * dof_b + cc] - g;
                S[static_cast<size_t>(rr) * dof_b + cc] = val;
                S[static_cast<size_t>(cc) * dof_b + rr] = val;
            }
        }

        int32_t c = r + 4;
        for (; c + 3 <= dof_b; c += 3) {
            const int32_t fnz_c0 = first_nz[c + 0] * 3;
            const int32_t fnz_c1 = first_nz[c + 1] * 3;
            const int32_t fnz_c2 = first_nz[c + 2] * 3;
            int32_t min_fnz_c = fnz_c0;
            if (fnz_c1 < min_fnz_c) min_fnz_c = fnz_c1;
            if (fnz_c2 < min_fnz_c) min_fnz_c = fnz_c2;

            const int32_t k0 = (min_fnz_r > min_fnz_c) ? min_fnz_r : min_fnz_c;
            double tile[12];
            if (k0 < dof_n) {
                syrk_4x3_kernel(W, dof_n, r, c, k0, dof_n, tile);
            } else {
                for (int t = 0; t < 12; ++t) tile[t] = 0.0;
            }
            for (int32_t dr = 0; dr < 4; ++dr) {
                const int32_t rr = r + dr;
                for (int32_t dc = 0; dc < 3; ++dc) {
                    const int32_t cc = c + dc;
                    const double val = C_active[static_cast<size_t>(rr) * dof_b + cc] - tile[dr * 3 + dc];
                    S[static_cast<size_t>(rr) * dof_b + cc] = val;
                    S[static_cast<size_t>(cc) * dof_b + rr] = val;
                }
            }
        }
        for (; c < dof_b; ++c) {
            const int32_t fc = first_nz[c] * 3;
            const double* pc = W + static_cast<size_t>(c) * dof_n;
            for (int32_t dr = 0; dr < 4; ++dr) {
                const int32_t rr = r + dr;
                const int32_t fr = first_nz[rr] * 3;
                const int32_t k0 = (fr > fc) ? fr : fc;
                const double g = (k0 < dof_n) ? dot_range_avx(W + static_cast<size_t>(rr) * dof_n, pc, k0, dof_n) : 0.0;
                const double val = C_active[static_cast<size_t>(rr) * dof_b + c] - g;
                S[static_cast<size_t>(rr) * dof_b + c] = val;
                S[static_cast<size_t>(c) * dof_b + rr] = val;
            }
        }
    }
    for (; r < dof_b; ++r) {
        const int32_t fr = first_nz[r] * 3;
        const double* pr = W + static_cast<size_t>(r) * dof_n;
        for (int32_t c = r; c < dof_b; ++c) {
            const int32_t fc = first_nz[c] * 3;
            const int32_t k0 = (fr > fc) ? fr : fc;
            const double g = (k0 < dof_n) ? dot_range_avx(pr, W + static_cast<size_t>(c) * dof_n, k0, dof_n) : 0.0;
            const double val = C_active[static_cast<size_t>(r) * dof_b + c] - g;
            S[static_cast<size_t>(r) * dof_b + c] = val;
            S[static_cast<size_t>(c) * dof_b + r] = val;
        }
    }
}

inline SchurCacheSlot* try_acquire_schur_slot(const StructuredSystem* sys) noexcept {
    const uintptr_t key = reinterpret_cast<uintptr_t>(sys);
    SchurCacheSlot* slots = dt_chain_state.schur_slots;

    // Pass 1: find existing slot owned by this StructuredSystem.
    for (int32_t i = 0; i < kSchurSlots; ++i) {
        if (__atomic_load_n(&slots[i].owner, __ATOMIC_ACQUIRE) == key) {
            if (__atomic_exchange_n(&slots[i].lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
                if (__atomic_load_n(&slots[i].owner, __ATOMIC_RELAXED) == key) {
                    return &slots[i];
                }
                __atomic_store_n(&slots[i].lock, 0u, __ATOMIC_RELEASE);
            }
            return nullptr;
        }
    }

    // Pass 2: claim an empty slot, or evict a free slot starting from hash(key).
    const int32_t start = static_cast<int32_t>((key >> 6) & (kSchurSlots - 1));
    for (int32_t pass = 0; pass < 2; ++pass) {
        for (int32_t k = 0; k < kSchurSlots; ++k) {
            const int32_t idx = (start + k) & (kSchurSlots - 1);
            const uintptr_t cur = __atomic_load_n(&slots[idx].owner, __ATOMIC_RELAXED);
            if (pass == 0 && cur != 0) {
                continue;
            }
            if (__atomic_exchange_n(&slots[idx].lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
                __atomic_store_n(&slots[idx].owner, key, __ATOMIC_RELEASE);
                slots[idx].valid_chunks = 0;
                return &slots[idx];
            }
        }
    }
    return nullptr;
}

inline void invalidate_schur_slot(const StructuredSystem* sys) noexcept {
    const uintptr_t key = reinterpret_cast<uintptr_t>(sys);
    SchurCacheSlot* slots = dt_chain_state.schur_slots;
    for (int32_t i = 0; i < kSchurSlots; ++i) {
        if (__atomic_load_n(&slots[i].owner, __ATOMIC_ACQUIRE) == key) {
            if (__atomic_exchange_n(&slots[i].lock, 1u, __ATOMIC_ACQUIRE) == 0u) {
                if (__atomic_load_n(&slots[i].owner, __ATOMIC_RELAXED) == key) {
                    slots[i].valid_chunks = 0;
                }
                __atomic_store_n(&slots[i].lock, 0u, __ATOMIC_RELEASE);
            }
            return;
        }
    }
}

// Fast zero check for a 3x3 double block (9 doubles = 72 bytes).
inline bool block9_is_zero(const double* p) noexcept {
    const __m256d z0 = _mm256_or_pd(_mm256_loadu_pd(p + 0), _mm256_loadu_pd(p + 4));
    const __m256d mask = _mm256_castsi256_pd(_mm256_set1_epi64x(0x7fffffffffffffffLL));
    const __m256d nz = _mm256_and_pd(z0, mask);
    return _mm256_testz_si256(_mm256_castpd_si256(nz), _mm256_castpd_si256(nz)) != 0 && (p[8] == 0.0);
}

// Outlined general dof_b > 6 cached Schur sum so the 14.6 KB G_sum stack frame NEVER triggers
// __chkstk probes on the dominant B == 1 (dof_b == 6) fast path!
__attribute__((noinline)) void compute_schur_general(StructuredSystem* sys,
                                                     int32_t start_node) noexcept {
    const int32_t N = sys->N;
    const int32_t dof_n = sys->dof_n;
    const int32_t dof_b = sys->dof_b;
    const double* W = sys->W_trans.begin;
    const double* C_active = sys->C_active.begin;
    const int32_t* first_nz = sys->first_nz_node.begin;
    double* S = sys->S_schur.begin;

    SchurCacheSlot* slot = (dof_b <= kMaxCachedDof && N > 0) ? try_acquire_schur_slot(sys) : nullptr;
    if (slot != nullptr) {
        const int32_t chunk_nodes = (N + kSchurChunks - 1) / kSchurChunks;
        const int32_t num_chunks = (N + chunk_nodes - 1) / chunk_nodes;
        const int32_t tri_len = (dof_b * (dof_b + 1)) >> 1;

        int32_t dirty_chunk = 0;
        if (sys->is_factored != 0 && slot->N == N && slot->dof_b == dof_b &&
            slot->chunk_nodes == chunk_nodes && slot->num_chunks == num_chunks &&
            slot->valid_chunks == num_chunks && start_node > 0) {
            dirty_chunk = start_node / chunk_nodes;
            if (dirty_chunk > num_chunks) {
                dirty_chunk = num_chunks;
            }
        } else {
            slot->N = N;
            slot->dof_b = dof_b;
            slot->chunk_nodes = chunk_nodes;
            slot->num_chunks = num_chunks;
            slot->valid_chunks = 0;
            dirty_chunk = 0;
        }

        if (dirty_chunk > 0) {
            __atomic_fetch_add(&dt_chain_state.schur_chunks_reused,
                               static_cast<uint64_t>(dirty_chunk), __ATOMIC_RELAXED);
        }
        const int32_t recomputed = num_chunks - dirty_chunk;
        if (recomputed > 0) {
            __atomic_fetch_add(&dt_chain_state.schur_chunks_computed,
                               static_cast<uint64_t>(recomputed), __ATOMIC_RELAXED);
        }

        for (int32_t p = dirty_chunk; p < num_chunks; ++p) {
            const int32_t col0 = p * chunk_nodes * 3;
            int32_t col1 = (p + 1) * chunk_nodes * 3;
            if (col1 > dof_n) col1 = dof_n;
            compute_chunk_gram_upper(W, first_nz, dof_b, dof_n, col0, col1, slot->chunk_gram[p]);
        }
        slot->valid_chunks = num_chunks;

        alignas(32) double G_sum[kUpperTriDoubles];
        copy_doubles_avx(G_sum, slot->chunk_gram[0], tri_len);
        for (int32_t p = 1; p < num_chunks; ++p) {
            const double* gp = slot->chunk_gram[p];
            int32_t t = 0;
            for (; t + 4 <= tri_len; t += 4) {
                _mm256_storeu_pd(G_sum + t,
                                 _mm256_add_pd(_mm256_loadu_pd(G_sum + t), _mm256_loadu_pd(gp + t)));
            }
            for (; t < tri_len; ++t) {
                G_sum[t] += gp[t];
            }
        }
        __atomic_store_n(&slot->lock, 0u, __ATOMIC_RELEASE);

        int32_t idx = 0;
        for (int32_t r = 0; r < dof_b; ++r) {
            const double* cr = C_active + static_cast<size_t>(r) * dof_b;
            double* sr = S + static_cast<size_t>(r) * dof_b;
            sr[r] = cr[r] - G_sum[idx++];
            for (int32_t c = r + 1; c < dof_b; ++c) {
                const double v = cr[c] - G_sum[idx++];
                sr[c] = v;
                S[static_cast<size_t>(c) * dof_b + r] = v;
            }
        }
    } else {
        __atomic_fetch_add(&dt_chain_state.schur_fallback_calls, 1u, __ATOMIC_RELAXED);
        compute_schur_direct_avx(W, C_active, first_nz, dof_b, dof_n, S);
    }
}

// Dedicated fused single-pass B == 1 (dof_b == 6) forward transform W = B L^{-T} + 6x6 Gram G = W W^T
// with slack-segment zero-skip (zero spinlock, zero 14.6 KB stack array, 1 pass over dirty suffix!).
inline void factor_schur_b1_fused(StructuredSystem* sys, int32_t start_node) noexcept {
    __atomic_fetch_add(&dt_chain_state.factor_b1_fast_calls, 1u, __ATOMIC_RELAXED);
    const int32_t N = sys->N;
    const int32_t dof_n = sys->dof_n;
    const double* L_diag = sys->L_diag.begin;
    const double* L_sub = sys->L_sub.begin;
    const int32_t* first_nz = sys->first_nz_node.begin;
    const double* C_active = sys->C_active.begin;
    double* W = sys->W_trans.begin;
    double* S = sys->S_schur.begin;

    int32_t min_fnz = first_nz[0];
    for (int k = 1; k < 6; ++k) {
        if (first_nz[k] < min_fnz) min_fnz = first_nz[k];
    }

    double* wr[6];
    for (int k = 0; k < 6; ++k) {
        wr[k] = W + static_cast<size_t>(k) * dof_n;
    }

    // 21 upper-triangular Gram accumulators for 6x6 symmetric W * W^T.
    double g[6][6];
    for (int r = 0; r < 6; ++r) {
        for (int c = r; c < 6; ++c) {
            g[r][c] = 0.0;
        }
    }

    if (min_fnz < N) {
        const int32_t ib = (start_node > min_fnz) ? start_node : min_fnz;

        // 1. Prefix [min_fnz .. ib): W is already transformed; accumulate its Gram in 4-wide AVX2.
        if (ib > min_fnz) {
            const int32_t col0 = min_fnz * 3;
            const int32_t col1 = ib * 3;
            for (int r = 0; r < 6; ++r) {
                const int32_t fr = first_nz[r] * 3;
                if (fr >= col1) continue;
                for (int c = r; c < 6; ++c) {
                    const int32_t fc = first_nz[c] * 3;
                    const int32_t k0 = (fr > fc) ? ((fr > col0) ? fr : col0) : ((fc > col0) ? fc : col0);
                    if (k0 < col1) {
                        g[r][c] = dot_range_avx(wr[r], wr[c], k0, col1);
                    }
                }
            }
        }

        // 2. Dirty suffix [ib .. N): fused W forward transform + immediate 6x6 Gram accumulation.
        double p0[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
        double p1[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
        double p2[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
        bool prev_nz = false;
        if (ib > 0) {
            const size_t pc = static_cast<size_t>(ib - 1) * 3;
            for (int k = 0; k < 6; ++k) {
                p0[k] = wr[k][pc + 0];
                p1[k] = wr[k][pc + 1];
                p2[k] = wr[k][pc + 2];
                if (p0[k] != 0.0 || p1[k] != 0.0 || p2[k] != 0.0) {
                    prev_nz = true;
                }
            }
        }

        uint64_t slack_skipped = 0u;
        for (int32_t i = ib; i < N; ++i) {
            const size_t col = static_cast<size_t>(i) * 3;
            const bool has_sub = (i > 0) && prev_nz && !block9_is_zero(L_sub + static_cast<size_t>(i - 1) * 9);

            if (!has_sub) {
                // Check if B_active[0..5, col..col+2] (already copied into W) is all-zero -> skip node!
                bool any_b = false;
                for (int k = 0; k < 6; ++k) {
                    if (wr[k][col + 0] != 0.0 || wr[k][col + 1] != 0.0 || wr[k][col + 2] != 0.0) {
                        any_b = true;
                        break;
                    }
                }
                if (!any_b) {
                    prev_nz = false;
                    ++slack_skipped;
                    continue;
                }
            }

            const double* ld = L_diag + static_cast<size_t>(i) * 9;
            const double inv0 = ld[1], inv1 = ld[2], inv2 = ld[5];
            const double l10 = ld[3], l20 = ld[6], l21 = ld[7];
            const double* ls = has_sub ? (L_sub + static_cast<size_t>(i - 1) * 9) : nullptr;

            double cur0[6], cur1[6], cur2[6];
            bool cur_nz = false;
            for (int k = 0; k < 6; ++k) {
                double x0 = wr[k][col + 0];
                double x1 = wr[k][col + 1];
                double x2 = wr[k][col + 2];
                if (has_sub) {
                    const double q0 = p0[k], q1 = p1[k], q2 = p2[k];
                    x0 -= ls[0] * q0 + ls[1] * q1 + ls[2] * q2;
                    x1 -= ls[3] * q0 + ls[4] * q1 + ls[5] * q2;
                    x2 -= ls[6] * q0 + ls[7] * q1 + ls[8] * q2;
                }
                const double w0 = x0 * inv0;
                const double w1 = (x1 - l10 * w0) * inv1;
                const double w2 = (x2 - l20 * w0 - l21 * w1) * inv2;
                wr[k][col + 0] = w0;
                wr[k][col + 1] = w1;
                wr[k][col + 2] = w2;
                cur0[k] = w0;
                cur1[k] = w1;
                cur2[k] = w2;
                p0[k] = w0;
                p1[k] = w1;
                p2[k] = w2;
                if (w0 != 0.0 || w1 != 0.0 || w2 != 0.0) {
                    cur_nz = true;
                }
            }
            prev_nz = cur_nz;
            if (cur_nz) {
                for (int r = 0; r < 6; ++r) {
                    const double a0 = cur0[r], a1 = cur1[r], a2 = cur2[r];
                    for (int c = r; c < 6; ++c) {
                        g[r][c] += a0 * cur0[c] + a1 * cur1[c] + a2 * cur2[c];
                    }
                }
            }
        }
        if (slack_skipped > 0u) {
            __atomic_fetch_add(&dt_chain_state.factor_slack_nodes_skipped, slack_skipped, __ATOMIC_RELAXED);
        }
    }

    // S = C_active - G (symmetric 6x6).
    for (int r = 0; r < 6; ++r) {
        const double* cr = C_active + r * 6;
        double* sr = S + r * 6;
        sr[r] = cr[r] - g[r][r];
        for (int c = r + 1; c < 6; ++c) {
            const double v = cr[c] - g[r][c];
            sr[c] = v;
            S[c * 6 + r] = v;
        }
    }
}

// Forward solve L * y = y in place (zero divisions using L_diag[i][1,2,5]).
inline void forward_solve_nodes(const StructuredSystem* sys, double* __restrict y) noexcept {
    const int32_t N = sys->N;
    const double* L_diag = sys->L_diag.begin;
    const double* L_sub = sys->L_sub.begin;
    double p0 = 0.0, p1 = 0.0, p2 = 0.0;
    for (int32_t i = 0; i < N; ++i) {
        const size_t c = static_cast<size_t>(i) * 3;
        double x0 = y[c + 0];
        double x1 = y[c + 1];
        double x2 = y[c + 2];
        if (i > 0) {
            const double* ls = L_sub + static_cast<size_t>(i - 1) * 9;
            x0 -= ls[0] * p0 + ls[1] * p1 + ls[2] * p2;
            x1 -= ls[3] * p0 + ls[4] * p1 + ls[5] * p2;
            x2 -= ls[6] * p0 + ls[7] * p1 + ls[8] * p2;
        }
        const double* ld = L_diag + static_cast<size_t>(i) * 9;
        x0 *= ld[1];
        x1 = (x1 - ld[3] * x0) * ld[2];
        x2 = (x2 - ld[6] * x0 - ld[7] * x1) * ld[5];
        y[c + 0] = x0;
        y[c + 1] = x1;
        y[c + 2] = x2;
        p0 = x0;
        p1 = x1;
        p2 = x2;
    }
}

// Backward solve L^T * x = x in place (zero divisions using L_diag[i][1,2,5]).
inline void back_solve_nodes(const StructuredSystem* sys, double* __restrict x) noexcept {
    const int32_t N = sys->N;
    if (N <= 0) {
        return;
    }
    const double* L_diag = sys->L_diag.begin;
    const double* L_sub = sys->L_sub.begin;
    double n0 = 0.0, n1 = 0.0, n2 = 0.0;
    for (int32_t i = N - 1; i >= 0; --i) {
        const size_t c = static_cast<size_t>(i) * 3;
        double x0 = x[c + 0];
        double x1 = x[c + 1];
        double x2 = x[c + 2];
        if (i + 1 < N) {
            const double* ls = L_sub + static_cast<size_t>(i) * 9;
            // Subtract L_sub[i]^T * x[i+1]
            x0 -= ls[0] * n0 + ls[3] * n1 + ls[6] * n2;
            x1 -= ls[1] * n0 + ls[4] * n1 + ls[7] * n2;
            x2 -= ls[2] * n0 + ls[5] * n1 + ls[8] * n2;
        }
        const double* ld = L_diag + static_cast<size_t>(i) * 9;
        x2 *= ld[5];
        x1 = (x1 - ld[7] * x2) * ld[2];
        x0 = (x0 - ld[6] * x2 - ld[3] * x1) * ld[1];
        x[c + 0] = x0;
        x[c + 1] = x1;
        x[c + 2] = x2;
        n0 = x0;
        n1 = x1;
        n2 = x2;
    }
}

}  // namespace

extern "C" {

// Full native AVX2+FMA replacement for StructuredSystem::BuildBase (0x14132c320).
// Eliminates ~70% redundant memset bandwidth (~350-850 KB/call), vectorizes reciprocals,
// skips zero-Jacobian dummy rows, and preserves caller ProblemDesc vector capacities via swap.
DT_MS_ABI void dt_chain_build_base(StructuredSystem* sys, ProblemDesc* desc) {
    __atomic_fetch_add(&dt_chain_state.build_base_calls, 1u, __ATOMIC_RELAXED);
    invalidate_schur_slot(sys);

    // 1. Exact pointer-swap of ProblemDesc (matches stock 0x14132c395..0x14132c830).
    {
        const int32_t tmp_n = sys->desc.num_nodes;
        sys->desc.num_nodes = desc->num_nodes;
        desc->num_nodes = tmp_n;
        const int32_t tmp_b = sys->desc.num_bodies;
        sys->desc.num_bodies = desc->num_bodies;
        desc->num_bodies = tmp_b;
        swap_raw_vec(sys->desc.node_inv_mass, desc->node_inv_mass);
        swap_raw_vec(sys->desc.body_inv_inertia_6x6, desc->body_inv_inertia_6x6);
        swap_raw_vec(sys->desc.row_node, desc->row_node);
        swap_raw_vec(sys->desc.row_J0, desc->row_J0);
        swap_raw_vec(sys->desc.row_J1, desc->row_J1);
        swap_raw_vec(sys->desc.row_compliance, desc->row_compliance);
        swap_raw_vec(sys->desc.row_is_unilateral, desc->row_is_unilateral);
        swap_raw_vec(sys->desc.row_body_ptr, desc->row_body_ptr);
        swap_raw_vec(sys->desc.row_body_idx, desc->row_body_idx);
        swap_raw_vec(sys->desc.row_body_jac, desc->row_body_jac);
    }

    const int32_t N = sys->desc.num_nodes;
    const int32_t M = static_cast<int32_t>(sys->desc.row_node.size());
    const int32_t dof_n = N * 3;
    const int32_t dof_b = sys->desc.num_bodies * 6;
    sys->N = N;
    sys->M = M;
    sys->dof_n = dof_n;
    sys->dof_b = dof_b;
    sys->has_bad_compliance = 0;
    sys->is_factored = 0;

    // 2. AVX2 node_mass[i] = (inv_mass[i] > 0) ? 1.0 / inv_mass[i] : 0.0.
    vec_reserve_uninit(sys->node_mass, static_cast<size_t>(N));
    if (N > 0) {
        const double* inv_m = sys->desc.node_inv_mass.begin;
        double* nmass = sys->node_mass.begin;
        const __m256d vzero = _mm256_setzero_pd();
        const __m256d vone = _mm256_set1_pd(1.0);
        int32_t i = 0;
        for (; i + 4 <= N; i += 4) {
            const __m256d im = _mm256_loadu_pd(inv_m + i);
            const __m256d pos = _mm256_cmp_pd(im, vzero, _CMP_GT_OQ);
            // Avoid dividing by zero/negative lanes by blending to 1.0 before vdivpd.
            const __m256d safe_im = _mm256_blendv_pd(vone, im, pos);
            const __m256d mass = _mm256_and_pd(pos, _mm256_div_pd(vone, safe_im));
            _mm256_storeu_pd(nmass + i, mass);
        }
        for (; i < N; ++i) {
            const double im = inv_m[i];
            nmass[i] = (im > 0.0) ? (1.0 / im) : 0.0;
        }
    }

    // 3. AVX2 row_weight[r] = 1.0 / compliance[r] + bad-compliance check.
    vec_reserve_uninit(sys->row_weight, static_cast<size_t>(M));
    if (M > 0) {
        const double* comp = sys->desc.row_compliance.begin;
        double* w_out = sys->row_weight.begin;
        const __m256d vzero = _mm256_setzero_pd();
        const __m256d vone = _mm256_set1_pd(1.0);
        const __m256d vmax = _mm256_set1_pd(kDblMax);
        uint8_t bad = 0;
        int32_t r = 0;
        for (; r + 4 <= M; r += 4) {
            const __m256d vc = _mm256_loadu_pd(comp + r);
            const __m256d ok = _mm256_and_pd(_mm256_cmp_pd(vc, vzero, _CMP_GT_OQ),
                                             _mm256_cmp_pd(vc, vmax, _CMP_LE_OQ));
            if (_mm256_movemask_pd(ok) != 0xF) {
                bad = 1;
            }
            _mm256_storeu_pd(w_out + r, _mm256_div_pd(vone, vc));
        }
        for (; r < M; ++r) {
            const double c = comp[r];
            if (!is_valid_pos(c)) {
                bad = 1;
            }
            w_out[r] = 1.0 / c;
        }
        sys->has_bad_compliance = bad;
    }

    // 4. Build CSR of unilateral rows per node (node_ineq_ptr, node_ineq_rows).
    vec_reserve_uninit(sys->node_ineq_ptr, static_cast<size_t>(N + 1));
    int32_t* ptr = sys->node_ineq_ptr.begin;
    zero_ints_avx(ptr, N + 1);
    const uint8_t* is_uni = sys->desc.row_is_unilateral.begin;
    const int32_t* r_node = sys->desc.row_node.begin;
    for (int32_t r = 0; r < M; ++r) {
        if (is_uni[r] != 0) {
            const int32_t rn = r_node[r];
            if (rn >= 0 && rn < N) {
                ptr[rn + 1] += 1;
            }
        }
    }
    for (int32_t i = 0; i < N; ++i) {
        ptr[i + 1] += ptr[i];
    }
    const int32_t total_ineq = ptr[N];
    vec_reserve_uninit(sys->node_ineq_rows, static_cast<size_t>(total_ineq));
    vec_reserve_uninit(sys->csr_cursor, static_cast<size_t>(N));
    int32_t* cursor = sys->csr_cursor.begin;
    for (int32_t i = 0; i < N; ++i) {
        cursor[i] = ptr[i];
    }
    int32_t* ineq_rows = sys->node_ineq_rows.begin;
    for (int32_t r = 0; r < M; ++r) {
        if (is_uni[r] != 0) {
            const int32_t rn = r_node[r];
            if (rn >= 0 && rn < N) {
                ineq_rows[cursor[rn]++] = r;
            }
        }
    }

    // 5. Zero ONLY the 4 base normal-equation matrices (D_base, L_base, B_base, C_base).
    const size_t nn9 = static_cast<size_t>(N) * 9;
    const size_t bn = static_cast<size_t>(dof_b) * static_cast<size_t>(dof_n);
    const size_t bb = static_cast<size_t>(dof_b) * static_cast<size_t>(dof_b);

    vec_reserve_uninit(sys->D_base, nn9);
    vec_reserve_uninit(sys->L_base, nn9);
    vec_reserve_uninit(sys->B_base, bn);
    vec_reserve_uninit(sys->C_base, bb);

    double* D_base = sys->D_base.begin;
    double* L_base = sys->L_base.begin;
    double* B_base = sys->B_base.begin;
    double* C_base = sys->C_base.begin;

    if (nn9 > 0) {
        zero_doubles_avx(D_base, static_cast<int32_t>(nn9));
        zero_doubles_avx(L_base, static_cast<int32_t>(nn9));
        const double* nmass = sys->node_mass.begin;
        for (int32_t i = 0; i < N; ++i) {
            const double diag = (nmass[i] > 0.0) ? nmass[i] : 1.0;
            double* db = D_base + static_cast<size_t>(i) * 9;
            db[0] = diag;
            db[4] = diag;
            db[8] = diag;
        }
    }
    if (bn > 0) {
        zero_doubles_avx(B_base, static_cast<int32_t>(bn));
    }
    if (bb > 0) {
        zero_doubles_avx(C_base, static_cast<int32_t>(bb));
    }

    // 6. Scatter bilateral rows into D_base, L_base, B_base, C_base (skipping dummy zero rows!).
    if (M > 0) {
        const double* nmass = sys->node_mass.begin;
        const double* w_ptr = sys->row_weight.begin;
        const double* J0 = sys->desc.row_J0.begin;
        const double* J1 = sys->desc.row_J1.begin;
        const int32_t* b_ptr = sys->desc.row_body_ptr.begin;

        for (int32_t r = 0; r < M; ++r) {
            if (is_uni[r] != 0) {
                continue;
            }
            const double* j0 = J0 + static_cast<size_t>(r) * 3;
            const double* j1 = J1 + static_cast<size_t>(r) * 3;
            const double j0x = j0[0], j0y = j0[1], j0z = j0[2];
            const double j1x = j1[0], j1y = j1[1], j1z = j1[2];
            const bool nz0 = (j0x != 0.0 || j0y != 0.0 || j0z != 0.0);
            const bool nz1 = (j1x != 0.0 || j1y != 0.0 || j1z != 0.0);
            const bool has_body = (dof_b > 0 && b_ptr[r] < b_ptr[r + 1]);
            if (!nz0 && !nz1 && !has_body) {
                continue;  // Zero-Jacobian dummy row (inactive wrap/lateral slot)!
            }

            const double w = w_ptr[r];
            const int32_t i = r_node[r];
            const bool free0 = (i >= 0 && i < N && nmass[i] > 0.0);
            const bool free1 = (i + 1 >= 0 && i + 1 < N && nmass[i + 1] > 0.0);

            if (free0 && nz0) {
                double* db = D_base + static_cast<size_t>(i) * 9;
                const double wx = w * j0x, wy = w * j0y, wz = w * j0z;
                const double d01 = wx * j0y, d02 = wx * j0z, d12 = wy * j0z;
                db[0] += wx * j0x;
                db[1] += d01; db[3] += d01;
                db[2] += d02; db[6] += d02;
                db[4] += wy * j0y;
                db[5] += d12; db[7] += d12;
                db[8] += wz * j0z;
            }
            if (free1 && nz1) {
                double* db = D_base + static_cast<size_t>(i + 1) * 9;
                const double wx = w * j1x, wy = w * j1y, wz = w * j1z;
                const double d01 = wx * j1y, d02 = wx * j1z, d12 = wy * j1z;
                db[0] += wx * j1x;
                db[1] += d01; db[3] += d01;
                db[2] += d02; db[6] += d02;
                db[4] += wy * j1y;
                db[5] += d12; db[7] += d12;
                db[8] += wz * j1z;
            }
            if (free0 && free1 && nz0 && nz1) {
                double* lb = L_base + static_cast<size_t>(i) * 9;
                const double w0 = w * j1x, w1 = w * j1y, w2 = w * j1z;
                lb[0] += w0 * j0x; lb[1] += w0 * j0y; lb[2] += w0 * j0z;
                lb[3] += w1 * j0x; lb[4] += w1 * j0y; lb[5] += w1 * j0z;
                lb[6] += w2 * j0x; lb[7] += w2 * j0y; lb[8] += w2 * j0z;
            }
            if (has_body) {
                scatter_row_bc(sys, r, 0, B_base, C_base);
            }
        }
    }

    // 7. Reserve factor/scratch buffers WITHOUT redundant memset (FactorActive/SolveActiveSet overwrite them!).
    const size_t dof_tot = static_cast<size_t>(dof_n + dof_b);
    vec_reserve_uninit(sys->L_diag, nn9);
    vec_reserve_uninit(sys->L_sub, nn9);
    vec_reserve_uninit(sys->B_active, bn);
    vec_reserve_uninit(sys->C_active, bb);
    vec_reserve_uninit(sys->S_schur, bb);
    vec_reserve_uninit(sys->W_trans, bn);
    vec_reserve_uninit(sys->A_body_lu, bb);
    vec_reserve_uninit(sys->first_nz_node, static_cast<size_t>(dof_b));
    vec_reserve_uninit(sys->body_lu_piv, static_cast<size_t>(dof_b));
    vec_reserve_uninit(sys->cached_active, static_cast<size_t>(M));
    vec_reserve_uninit(sys->cur_active, static_cast<size_t>(M));
    vec_reserve_uninit(sys->next_active, static_cast<size_t>(M));
    vec_reserve_uninit(sys->trial_x, dof_tot);
    vec_reserve_uninit(sys->trial_body_imp, static_cast<size_t>(dof_b));
    vec_reserve_uninit(sys->cur_g, static_cast<size_t>(M));
    vec_reserve_uninit(sys->trial_g, static_cast<size_t>(M));
}

// Reworked replacement for StructuredSystem::FactorActive (0x14132f740).
DT_MS_ABI uint8_t dt_chain_factor_active(StructuredSystem* sys,
                                              const RawVec<uint8_t>* active,
                                              int32_t start_node) {
    __atomic_fetch_add(&dt_chain_state.factor_calls, 1u, __ATOMIC_RELAXED);

    const int32_t N = sys->N;
    const int32_t dof_n = sys->dof_n;
    const int32_t dof_b = sys->dof_b;
    if (start_node < 0) {
        start_node = 0;
    }

    const uint8_t* active_ptr = active->begin;
    const int32_t* ineq_ptr = sys->node_ineq_ptr.begin;
    const int32_t* ineq_rows = sys->node_ineq_rows.begin;

    // 1. Update B_active suffix and full C_active when coupled bodies exist.
    if (dof_b > 0) {
        const int32_t col_start = start_node * 3;
        const int32_t col_count = dof_n - col_start;
        double* B_active = sys->B_active.begin;
        const double* B_base = sys->B_base.begin;
        if (col_count > 0) {
            for (int32_t k = 0; k < dof_b; ++k) {
                const size_t off = static_cast<size_t>(k) * dof_n + col_start;
                copy_doubles_avx(B_active + off, B_base + off, col_count);
            }
        }

        vec_assign_copy(sys->C_active, sys->C_base);
        double* C_active = sys->C_active.begin;

        // Scatter active unilateral rows into B_active (suffix >= start_node) and C_active (all).
        // Fast inline b_ptr check skips 95%+ of ground/segment rows that touch zero bodies.
        const int32_t row_begin_b = (start_node > 0) ? ineq_ptr[start_node - 1] : 0;
        const int32_t total_ineq = ineq_ptr[N];
        const int32_t* b_ptr = sys->desc.row_body_ptr.begin;
        for (int32_t idx = 0; idx < total_ineq; ++idx) {
            const int32_t r = ineq_rows[idx];
            if (active_ptr[r] == 0 || b_ptr[r] == b_ptr[r + 1]) {
                continue;
            }
            double* b_target = (idx >= row_begin_b) ? B_active : nullptr;
            scatter_row_bc(sys, r, start_node, b_target, C_active);
        }

        // Recompute first_nz_node[k] and copy B_active suffix -> W_trans suffix.
        int32_t* first_nz = sys->first_nz_node.begin;
        double* W = sys->W_trans.begin;
        for (int32_t k = 0; k < dof_b; ++k) {
            const size_t row_off = static_cast<size_t>(k) * dof_n;
            first_nz[k] = find_first_nz_node_avx(B_active + row_off, N, dof_n);
            if (col_count > 0) {
                copy_doubles_avx(W + row_off + col_start, B_active + row_off + col_start, col_count);
            }
        }
    }

    // 2. Incremental suffix block-tridiagonal Cholesky (i = start_node .. N-1).
    if (start_node < N) {
        const double* node_mass = sys->node_mass.begin;
        const double* row_weight = sys->row_weight.begin;
        const double* J0 = sys->desc.row_J0.begin;
        const double* J1 = sys->desc.row_J1.begin;
        const double* D_base = sys->D_base.begin;
        const double* L_base = sys->L_base.begin;
        double* L_diag = sys->L_diag.begin;
        double* L_sub = sys->L_sub.begin;

        for (int32_t i = start_node; i < N; ++i) {
            const double* db = D_base + static_cast<size_t>(i) * 9;
            // Only lower triangle of symmetric 3x3 D is needed: (00, 10, 11, 20, 21, 22).
            double d00 = db[0];
            double d10 = db[3];
            double d11 = db[4];
            double d20 = db[6];
            double d21 = db[7];
            double d22 = db[8];

            const bool free_i = (node_mass[i] > 0.0);
            if (free_i) {
                const int32_t a0 = ineq_ptr[i];
                const int32_t a1 = ineq_ptr[i + 1];
                for (int32_t idx = a0; idx < a1; ++idx) {
                    const int32_t r = ineq_rows[idx];
                    if (active_ptr[r] == 0) continue;
                    const double w = row_weight[r];
                    const double* j = J0 + static_cast<size_t>(r) * 3;
                    const double wx = w * j[0], wy = w * j[1], wz = w * j[2];
                    d00 += wx * j[0];
                    d10 += wy * j[0];
                    d11 += wy * j[1];
                    d20 += wz * j[0];
                    d21 += wz * j[1];
                    d22 += wz * j[2];
                }
                if (i > 0) {
                    const int32_t p0 = ineq_ptr[i - 1];
                    const int32_t p1 = a0;
                    for (int32_t idx = p0; idx < p1; ++idx) {
                        const int32_t r = ineq_rows[idx];
                        if (active_ptr[r] == 0) continue;
                        const double w = row_weight[r];
                        const double* j = J1 + static_cast<size_t>(r) * 3;
                        const double wx = w * j[0], wy = w * j[1], wz = w * j[2];
                        d00 += wx * j[0];
                        d10 += wy * j[0];
                        d11 += wy * j[1];
                        d20 += wz * j[0];
                        d21 += wz * j[1];
                        d22 += wz * j[2];
                    }
                }
            }

            if (i > 0) {
                const double* ls = L_sub + static_cast<size_t>(i - 1) * 9;
                if (!block9_is_zero(ls)) {
                    d00 -= ls[0] * ls[0] + ls[1] * ls[1] + ls[2] * ls[2];
                    d10 -= ls[3] * ls[0] + ls[4] * ls[1] + ls[5] * ls[2];
                    d11 -= ls[3] * ls[3] + ls[4] * ls[4] + ls[5] * ls[5];
                    d20 -= ls[6] * ls[0] + ls[7] * ls[1] + ls[8] * ls[2];
                    d21 -= ls[6] * ls[3] + ls[7] * ls[4] + ls[8] * ls[5];
                    d22 -= ls[6] * ls[6] + ls[7] * ls[7] + ls[8] * ls[8];
                }
            }

            if (!is_valid_pos(d00)) return 0;
            const double l00 = sqrt_d(d00);
            const double inv0 = 1.0 / l00;
            const double l10 = d10 * inv0;
            const double l20 = d20 * inv0;

            const double t11 = d11 - l10 * l10;
            if (!is_valid_pos(t11)) return 0;
            const double l11 = sqrt_d(t11);
            const double inv1 = 1.0 / l11;
            const double l21 = (d21 - l20 * l10) * inv1;

            const double t22 = d22 - l20 * l20 - l21 * l21;
            if (!is_valid_pos(t22)) return 0;
            const double l22 = sqrt_d(t22);
            const double inv2 = 1.0 / l22;

            double* ld = L_diag + static_cast<size_t>(i) * 9;
            ld[0] = l00;
            ld[1] = inv0;  // precomputed reciprocal in unused upper-tri slot
            ld[2] = inv1;
            ld[3] = l10;
            ld[4] = l11;
            ld[5] = inv2;
            ld[6] = l20;
            ld[7] = l21;
            ld[8] = l22;

            if (i + 1 < N) {
                const double* lb = L_base + static_cast<size_t>(i) * 9;
                double s0 = lb[0], s1 = lb[1], s2 = lb[2];
                double s3 = lb[3], s4 = lb[4], s5 = lb[5];
                double s6 = lb[6], s7 = lb[7], s8 = lb[8];

                if (free_i && node_mass[i + 1] > 0.0) {
                    const int32_t a0 = ineq_ptr[i];
                    const int32_t a1 = ineq_ptr[i + 1];
                    for (int32_t idx = a0; idx < a1; ++idx) {
                        const int32_t r = ineq_rows[idx];
                        if (active_ptr[r] == 0) continue;
                        const double w = row_weight[r];
                        const double* j0 = J0 + static_cast<size_t>(r) * 3;
                        const double* j1 = J1 + static_cast<size_t>(r) * 3;
                        const double w0 = w * j1[0], w1 = w * j1[1], w2 = w * j1[2];
                        s0 += w0 * j0[0]; s1 += w0 * j0[1]; s2 += w0 * j0[2];
                        s3 += w1 * j0[0]; s4 += w1 * j0[1]; s5 += w1 * j0[2];
                        s6 += w2 * j0[0]; s7 += w2 * j0[1]; s8 += w2 * j0[2];
                    }
                }

                // Solve L_sub[i] = L_block * L_diag[i]^{-T} with zero divisions (skip if slack zero!).
                double* ls = L_sub + static_cast<size_t>(i) * 9;
                if (s0 == 0.0 && s1 == 0.0 && s2 == 0.0 &&
                    s3 == 0.0 && s4 == 0.0 && s5 == 0.0 &&
                    s6 == 0.0 && s7 == 0.0 && s8 == 0.0) {
                    const __m256d vz = _mm256_setzero_pd();
                    _mm256_storeu_pd(ls + 0, vz);
                    _mm256_storeu_pd(ls + 4, vz);
                    ls[8] = 0.0;
                } else {
                    const double a0 = s0 * inv0;
                    const double a1 = (s1 - a0 * l10) * inv1;
                    const double a2 = (s2 - a0 * l20 - a1 * l21) * inv2;
                    ls[0] = a0; ls[1] = a1; ls[2] = a2;

                    const double b0 = s3 * inv0;
                    const double b1 = (s4 - b0 * l10) * inv1;
                    const double b2 = (s5 - b0 * l20 - b1 * l21) * inv2;
                    ls[3] = b0; ls[4] = b1; ls[5] = b2;

                    const double c0 = s6 * inv0;
                    const double c1 = (s7 - c0 * l10) * inv1;
                    const double c2 = (s8 - c0 * l20 - c1 * l21) * inv2;
                    ls[6] = c0; ls[7] = c1; ls[8] = c2;
                }
            }
        }
    }

    if (dof_b <= 0) {
        return 1;
    }

    // 3 & 4. Forward transform W = B_active * L^{-T} and Schur complement S = C_active - W * W^T.
    if (dof_b == 6) {
        factor_schur_b1_fused(sys, start_node);
    } else {
        const double* L_diag = sys->L_diag.begin;
        const double* L_sub = sys->L_sub.begin;
        const int32_t* first_nz = sys->first_nz_node.begin;
        double* W = sys->W_trans.begin;

        int32_t k = 0;
        for (; k + 4 <= dof_b; k += 4) {
            int32_t min_fnz = first_nz[k];
            if (first_nz[k + 1] < min_fnz) min_fnz = first_nz[k + 1];
            if (first_nz[k + 2] < min_fnz) min_fnz = first_nz[k + 2];
            if (first_nz[k + 3] < min_fnz) min_fnz = first_nz[k + 3];
            const int32_t ib = (start_node > min_fnz) ? start_node : min_fnz;
            if (ib < N) {
                forward_transform_W_4rows(L_diag, L_sub, W, dof_n, N, k, ib);
            }
        }
        for (; k < dof_b; ++k) {
            const int32_t ib = (start_node > first_nz[k]) ? start_node : first_nz[k];
            if (ib < N) {
                forward_transform_1row(L_diag, L_sub, W + static_cast<size_t>(k) * dof_n, N, ib);
            }
        }
        compute_schur_general(sys, start_node);
    }

    // 5. Singularity-safe A_body = I + M_b^{-1} * S (AVX2+FMA) and dense LU with partial pivoting.
    {
        const double* inv_I = sys->desc.body_inv_inertia_6x6.begin;
        const double* S = sys->S_schur.begin;
        double* A = sys->A_body_lu.begin;

        for (int32_t row = 0; row < dof_b; ++row) {
            const int32_t b = row / 6;
            const int32_t lr = row - b * 6;
            const double* mi = inv_I + static_cast<size_t>(b * 36 + lr * 6);
            const double* s0 = S + static_cast<size_t>(b * 6 + 0) * dof_b;
            const double* s1 = S + static_cast<size_t>(b * 6 + 1) * dof_b;
            const double* s2 = S + static_cast<size_t>(b * 6 + 2) * dof_b;
            const double* s3 = S + static_cast<size_t>(b * 6 + 3) * dof_b;
            const double* s4 = S + static_cast<size_t>(b * 6 + 4) * dof_b;
            const double* s5 = S + static_cast<size_t>(b * 6 + 5) * dof_b;
            double* ar = A + static_cast<size_t>(row) * dof_b;

            const __m256d m0 = _mm256_set1_pd(mi[0]);
            const __m256d m1 = _mm256_set1_pd(mi[1]);
            const __m256d m2 = _mm256_set1_pd(mi[2]);
            const __m256d m3 = _mm256_set1_pd(mi[3]);
            const __m256d m4 = _mm256_set1_pd(mi[4]);
            const __m256d m5 = _mm256_set1_pd(mi[5]);

            int32_t c = 0;
            for (; c + 4 <= dof_b; c += 4) {
                __m256d acc = _mm256_mul_pd(m0, _mm256_loadu_pd(s0 + c));
                acc = _mm256_fmadd_pd(m1, _mm256_loadu_pd(s1 + c), acc);
                acc = _mm256_fmadd_pd(m2, _mm256_loadu_pd(s2 + c), acc);
                acc = _mm256_fmadd_pd(m3, _mm256_loadu_pd(s3 + c), acc);
                acc = _mm256_fmadd_pd(m4, _mm256_loadu_pd(s4 + c), acc);
                acc = _mm256_fmadd_pd(m5, _mm256_loadu_pd(s5 + c), acc);
                _mm256_storeu_pd(ar + c, acc);
            }
            for (; c < dof_b; ++c) {
                ar[c] = mi[0] * s0[c] + mi[1] * s1[c] + mi[2] * s2[c] +
                        mi[3] * s3[c] + mi[4] * s4[c] + mi[5] * s5[c];
            }
            ar[row] += 1.0;
        }

        // Dense LU with partial pivoting on A (dof_b x dof_b).
        int32_t* piv = sys->body_lu_piv.begin;
        for (int32_t k = 0; k < dof_b; ++k) {
            int32_t p = k;
            double max_abs = fabs_d(A[static_cast<size_t>(k) * dof_b + k]);
            for (int32_t r = k + 1; r < dof_b; ++r) {
                const double v = fabs_d(A[static_cast<size_t>(r) * dof_b + k]);
                if (v > max_abs) {
                    max_abs = v;
                    p = r;
                }
            }
            piv[k] = p;
            if (p != k) {
                double* rk = A + static_cast<size_t>(k) * dof_b;
                double* rp = A + static_cast<size_t>(p) * dof_b;
                int32_t c = 0;
                for (; c + 4 <= dof_b; c += 4) {
                    __m256d vk = _mm256_loadu_pd(rk + c);
                    __m256d vp = _mm256_loadu_pd(rp + c);
                    _mm256_storeu_pd(rk + c, vp);
                    _mm256_storeu_pd(rp + c, vk);
                }
                for (; c < dof_b; ++c) {
                    const double tmp = rk[c];
                    rk[c] = rp[c];
                    rp[c] = tmp;
                }
            }

            const double diag = A[static_cast<size_t>(k) * dof_b + k];
            const double abs_diag = fabs_d(diag);
            if (!is_valid_pos(abs_diag)) {
                return 0;
            }
            if (k + 1 == dof_b) {
                break;
            }

            const double inv_diag = 1.0 / diag;
            const double* rk = A + static_cast<size_t>(k) * dof_b;
            for (int32_t r = k + 1; r < dof_b; ++r) {
                double* rr = A + static_cast<size_t>(r) * dof_b;
                const double mult = rr[k] * inv_diag;
                rr[k] = mult;
                if (mult == 0.0) {
                    continue;
                }
                const __m256d vm = _mm256_set1_pd(mult);
                int32_t c = k + 1;
                for (; c + 4 <= dof_b; c += 4) {
                    _mm256_storeu_pd(rr + c,
                                     _mm256_fnmadd_pd(vm, _mm256_loadu_pd(rk + c), _mm256_loadu_pd(rr + c)));
                }
                for (; c < dof_b; ++c) {
                    rr[c] -= mult * rk[c];
                }
            }
        }
    }

    return 1;
}

// Reworked replacement for StructuredSystem::SolveActiveLinear (0x141331da0).
DT_MS_ABI uint8_t dt_chain_solve_active_linear(StructuredSystem* sys,
                                                    const RawVec<uint8_t>* active,
                                                    const RawVec<double>* c_eff,
                                                    RawVec<double>* x_out,
                                                    RawVec<double>* body_imp_out,
                                                    int32_t* refactor_count_io) {
    __atomic_fetch_add(&dt_chain_state.solve_linear_calls, 1u, __ATOMIC_RELAXED);

    const int32_t N = sys->N;
    const int32_t M = sys->M;
    const int32_t dof_n = sys->dof_n;
    const int32_t dof_b = sys->dof_b;

    // 1. Ensure factorization matches active set (incremental from earliest changed node).
    if (sys->is_factored == 0) {
        if (N > 0 || dof_b > 0) {
            if (refactor_count_io != nullptr) {
                *refactor_count_io += 1;
            }
            const uint8_t ok = dt_chain_factor_active(sys, active, 0);
            sys->is_factored = ok;
            vec_assign_copy(sys->cached_active, *active);
            if (ok == 0) {
                return 0;
            }
        }
    } else {
        const int32_t* ineq_begin = sys->node_ineq_rows.begin;
        const int32_t* ineq_end = sys->node_ineq_rows.end;
        const uint8_t* a_ptr = active->begin;
        const uint8_t* ca_ptr = sys->cached_active.begin;
        const int32_t* r_node = sys->desc.row_node.begin;
        int32_t min_node = N;
        // node_ineq_rows is CSR-ordered by ascending node (0..N-1), so first mismatch IS min_node!
        for (const int32_t* p = ineq_begin; p != ineq_end; ++p) {
            const int32_t r = *p;
            if (a_ptr[r] != ca_ptr[r]) {
                min_node = r_node[r];
                break;
            }
        }
        if (min_node < N) {
            if (refactor_count_io != nullptr) {
                *refactor_count_io += 1;
            }
            const uint8_t ok = dt_chain_factor_active(sys, active, min_node);
            sys->is_factored = ok;
            vec_assign_copy(sys->cached_active, *active);
            if (ok == 0) {
                return 0;
            }
        }
    }

    // 2. Assemble RHS (f_n -> solve_y_n, f_b -> solve_f_b).
    vec_assign_zero(sys->solve_y_n, static_cast<size_t>(dof_n));
    vec_assign_zero(sys->solve_f_b, static_cast<size_t>(dof_b));

    double* y_n = sys->solve_y_n.begin;
    double* f_b = sys->solve_f_b.begin;

    if (M > 0) {
        const uint8_t* is_uni = sys->desc.row_is_unilateral.begin;
        const uint8_t* a_ptr = active->begin;
        const double* c_ptr = c_eff->begin;
        const double* w_ptr = sys->row_weight.begin;
        const int32_t* r_node = sys->desc.row_node.begin;
        const double* nmass = sys->node_mass.begin;
        const double* J0 = sys->desc.row_J0.begin;
        const double* J1 = sys->desc.row_J1.begin;
        const int32_t* b_ptr = sys->desc.row_body_ptr.begin;
        const int32_t* b_idx = sys->desc.row_body_idx.begin;
        const double* b_jac = sys->desc.row_body_jac.begin;

        for (int32_t r = 0; r < M; ++r) {
            if (is_uni[r] != 0 && a_ptr[r] == 0) {
                continue;
            }
            const double s = -c_ptr[r] * w_ptr[r];
            const int32_t i = r_node[r];
            if (i < N && nmass[i] > 0.0) {
                const double* j0 = J0 + static_cast<size_t>(r) * 3;
                double* dst = y_n + static_cast<size_t>(i) * 3;
                dst[0] += s * j0[0];
                dst[1] += s * j0[1];
                dst[2] += s * j0[2];
            }
            if (i + 1 < N && nmass[i + 1] > 0.0) {
                const double* j1 = J1 + static_cast<size_t>(r) * 3;
                double* dst = y_n + static_cast<size_t>(i + 1) * 3;
                dst[0] += s * j1[0];
                dst[1] += s * j1[1];
                dst[2] += s * j1[2];
            }
            const int32_t p0 = b_ptr[r];
            const int32_t p1 = b_ptr[r + 1];
            for (int32_t p = p0; p < p1; ++p) {
                double* dst = f_b + static_cast<size_t>(b_idx[p]) * 6;
                const double* jb = b_jac + static_cast<size_t>(p) * 6;
                dst[0] += s * jb[0];
                dst[1] += s * jb[1];
                dst[2] += s * jb[2];
                dst[3] += s * jb[3];
                dst[4] += s * jb[4];
                dst[5] += s * jb[5];
            }
        }
    }

    // 3. Forward solve L * y_n = f_n.
    if (N > 0) {
        forward_solve_nodes(sys, y_n);
    }

    vec_resize_uninit(*x_out, static_cast<size_t>(dof_n + dof_b));
    vec_resize_uninit(*body_imp_out, static_cast<size_t>(dof_b));

    if (dof_b == 0) {
        if (N > 0) {
            back_solve_nodes(sys, y_n);
            copy_doubles_avx(x_out->begin, y_n, dof_n);
        }
        return 1;
    }

    // 4. Compute r_b = f_b - W * y_n (fused 6-row single-pass for B==1; 4-row AVX2 for general B).
    vec_resize_uninit(sys->solve_r_b, static_cast<size_t>(dof_b));
    vec_resize_uninit(sys->solve_x_b, static_cast<size_t>(dof_b));
    double* r_b = sys->solve_r_b.begin;
    double* x_b = sys->solve_x_b.begin;
    const double* W = sys->W_trans.begin;
    const int32_t* first_nz = sys->first_nz_node.begin;

    if (dof_b == 6) {
        int32_t min_fnz = first_nz[0];
        for (int j = 1; j < 6; ++j) {
            if (first_nz[j] < min_fnz) min_fnz = first_nz[j];
        }
        const int32_t c0 = min_fnz * 3;
        if (c0 >= dof_n) {
            for (int j = 0; j < 6; ++j) r_b[j] = f_b[j];
        } else {
            const double* w0 = W + static_cast<size_t>(0) * dof_n;
            const double* w1 = W + static_cast<size_t>(1) * dof_n;
            const double* w2 = W + static_cast<size_t>(2) * dof_n;
            const double* w3 = W + static_cast<size_t>(3) * dof_n;
            const double* w4 = W + static_cast<size_t>(4) * dof_n;
            const double* w5 = W + static_cast<size_t>(5) * dof_n;
            __m256d a0 = _mm256_setzero_pd(), a1 = _mm256_setzero_pd(), a2 = _mm256_setzero_pd();
            __m256d a3 = _mm256_setzero_pd(), a4 = _mm256_setzero_pd(), a5 = _mm256_setzero_pd();
            int32_t c = c0;
            for (; c + 4 <= dof_n; c += 4) {
                const __m256d vy = _mm256_loadu_pd(y_n + c);
                a0 = _mm256_fmadd_pd(_mm256_loadu_pd(w0 + c), vy, a0);
                a1 = _mm256_fmadd_pd(_mm256_loadu_pd(w1 + c), vy, a1);
                a2 = _mm256_fmadd_pd(_mm256_loadu_pd(w2 + c), vy, a2);
                a3 = _mm256_fmadd_pd(_mm256_loadu_pd(w3 + c), vy, a3);
                a4 = _mm256_fmadd_pd(_mm256_loadu_pd(w4 + c), vy, a4);
                a5 = _mm256_fmadd_pd(_mm256_loadu_pd(w5 + c), vy, a5);
            }
            double s0 = hsum256(a0), s1 = hsum256(a1), s2 = hsum256(a2);
            double s3 = hsum256(a3), s4 = hsum256(a4), s5 = hsum256(a5);
            for (; c < dof_n; ++c) {
                const double yv = y_n[c];
                s0 += w0[c] * yv; s1 += w1[c] * yv; s2 += w2[c] * yv;
                s3 += w3[c] * yv; s4 += w4[c] * yv; s5 += w5[c] * yv;
            }
            r_b[0] = f_b[0] - s0; r_b[1] = f_b[1] - s1; r_b[2] = f_b[2] - s2;
            r_b[3] = f_b[3] - s3; r_b[4] = f_b[4] - s4; r_b[5] = f_b[5] - s5;
        }
    } else {
        int32_t k = 0;
        for (; k + 4 <= dof_b; k += 4) {
            int32_t min_fnz = first_nz[k];
            if (first_nz[k + 1] < min_fnz) min_fnz = first_nz[k + 1];
            if (first_nz[k + 2] < min_fnz) min_fnz = first_nz[k + 2];
            if (first_nz[k + 3] < min_fnz) min_fnz = first_nz[k + 3];
            const int32_t c0 = min_fnz * 3;
            if (c0 >= dof_n) {
                r_b[k + 0] = f_b[k + 0];
                r_b[k + 1] = f_b[k + 1];
                r_b[k + 2] = f_b[k + 2];
                r_b[k + 3] = f_b[k + 3];
                continue;
            }
            const double* w0 = W + static_cast<size_t>(k + 0) * dof_n;
            const double* w1 = W + static_cast<size_t>(k + 1) * dof_n;
            const double* w2 = W + static_cast<size_t>(k + 2) * dof_n;
            const double* w3 = W + static_cast<size_t>(k + 3) * dof_n;
            __m256d a0 = _mm256_setzero_pd();
            __m256d a1 = _mm256_setzero_pd();
            __m256d a2 = _mm256_setzero_pd();
            __m256d a3 = _mm256_setzero_pd();
            int32_t c = c0;
            for (; c + 4 <= dof_n; c += 4) {
                const __m256d vy = _mm256_loadu_pd(y_n + c);
                a0 = _mm256_fmadd_pd(_mm256_loadu_pd(w0 + c), vy, a0);
                a1 = _mm256_fmadd_pd(_mm256_loadu_pd(w1 + c), vy, a1);
                a2 = _mm256_fmadd_pd(_mm256_loadu_pd(w2 + c), vy, a2);
                a3 = _mm256_fmadd_pd(_mm256_loadu_pd(w3 + c), vy, a3);
            }
            double s0 = hsum256(a0), s1 = hsum256(a1), s2 = hsum256(a2), s3 = hsum256(a3);
            for (; c < dof_n; ++c) {
                const double yv = y_n[c];
                s0 += w0[c] * yv;
                s1 += w1[c] * yv;
                s2 += w2[c] * yv;
                s3 += w3[c] * yv;
            }
            r_b[k + 0] = f_b[k + 0] - s0;
            r_b[k + 1] = f_b[k + 1] - s1;
            r_b[k + 2] = f_b[k + 2] - s2;
            r_b[k + 3] = f_b[k + 3] - s3;
        }
        for (; k < dof_b; ++k) {
            const int32_t c0 = first_nz[k] * 3;
            const double d = (c0 < dof_n) ? dot_range_avx(W + static_cast<size_t>(k) * dof_n, y_n, c0, dof_n) : 0.0;
            r_b[k] = f_b[k] - d;
        }
    }

    // 5. x_b = M_b^{-1} * r_b, then pivoted LU solve A_body_lu * x_b = x_b.
    const double* inv_I = sys->desc.body_inv_inertia_6x6.begin;
    for (int32_t row = 0; row < dof_b; ++row) {
        const int32_t b = row / 6;
        const double* mi = inv_I + static_cast<size_t>(row) * 6;
        const double* rb = r_b + b * 6;
        x_b[row] = mi[0] * rb[0] + mi[1] * rb[1] + mi[2] * rb[2] +
                   mi[3] * rb[3] + mi[4] * rb[4] + mi[5] * rb[5];
    }

    const int32_t* piv = sys->body_lu_piv.begin;
    for (int32_t i = 0; i < dof_b; ++i) {
        const int32_t p = piv[i];
        if (p != i) {
            const double tmp = x_b[i];
            x_b[i] = x_b[p];
            x_b[p] = tmp;
        }
    }

    const double* A = sys->A_body_lu.begin;
    for (int32_t i = 1; i < dof_b; ++i) {
        const double* ar = A + static_cast<size_t>(i) * dof_b;
        x_b[i] -= dot_range_avx(ar, x_b, 0, i);
    }
    for (int32_t i = dof_b - 1; i >= 0; --i) {
        const double* ar = A + static_cast<size_t>(i) * dof_b;
        double sum = x_b[i];
        if (i + 1 < dof_b) {
            sum -= dot_range_avx(ar, x_b, i + 1, dof_b);
        }
        x_b[i] = sum / ar[i];
    }

    // 6. Recover body_imp = r_b - S * x_b, copy x_b -> x_out[dof_n:], and update y_n -= W^T * x_b.
    const double* S = sys->S_schur.begin;
    double* b_imp = body_imp_out->begin;
    double* x_body_dst = x_out->begin + dof_n;
    for (int32_t i = 0; i < dof_b; ++i) {
        b_imp[i] = r_b[i] - dot_range_avx(S + static_cast<size_t>(i) * dof_b, x_b, 0, dof_b);
        x_body_dst[i] = x_b[i];
    }

    // Fused single-pass 6-row y_n -= W^T * x_b for B==1 (3x less y_n memory traffic than 4+1+1!).
    if (dof_b == 6) {
        const double x0 = x_b[0], x1 = x_b[1], x2 = x_b[2], x3 = x_b[3], x4 = x_b[4], x5 = x_b[5];
        if (x0 != 0.0 || x1 != 0.0 || x2 != 0.0 || x3 != 0.0 || x4 != 0.0 || x5 != 0.0) {
            int32_t min_fnz = N;
            for (int j = 0; j < 6; ++j) {
                if (x_b[j] != 0.0 && first_nz[j] < min_fnz) min_fnz = first_nz[j];
            }
            const int32_t c0 = min_fnz * 3;
            if (c0 < dof_n) {
                const double* w0 = W + static_cast<size_t>(0) * dof_n;
                const double* w1 = W + static_cast<size_t>(1) * dof_n;
                const double* w2 = W + static_cast<size_t>(2) * dof_n;
                const double* w3 = W + static_cast<size_t>(3) * dof_n;
                const double* w4 = W + static_cast<size_t>(4) * dof_n;
                const double* w5 = W + static_cast<size_t>(5) * dof_n;
                const __m256d vx0 = _mm256_set1_pd(x0), vx1 = _mm256_set1_pd(x1), vx2 = _mm256_set1_pd(x2);
                const __m256d vx3 = _mm256_set1_pd(x3), vx4 = _mm256_set1_pd(x4), vx5 = _mm256_set1_pd(x5);
                int32_t c = c0;
                for (; c + 4 <= dof_n; c += 4) {
                    __m256d vy = _mm256_loadu_pd(y_n + c);
                    vy = _mm256_fnmadd_pd(vx0, _mm256_loadu_pd(w0 + c), vy);
                    vy = _mm256_fnmadd_pd(vx1, _mm256_loadu_pd(w1 + c), vy);
                    vy = _mm256_fnmadd_pd(vx2, _mm256_loadu_pd(w2 + c), vy);
                    vy = _mm256_fnmadd_pd(vx3, _mm256_loadu_pd(w3 + c), vy);
                    vy = _mm256_fnmadd_pd(vx4, _mm256_loadu_pd(w4 + c), vy);
                    vy = _mm256_fnmadd_pd(vx5, _mm256_loadu_pd(w5 + c), vy);
                    _mm256_storeu_pd(y_n + c, vy);
                }
                for (; c < dof_n; ++c) {
                    y_n[c] -= x0 * w0[c] + x1 * w1[c] + x2 * w2[c] + x3 * w3[c] + x4 * w4[c] + x5 * w5[c];
                }
            }
        }
    } else {
        int32_t r = 0;
        for (; r + 4 <= dof_b; r += 4) {
            const double x0 = x_b[r + 0], x1 = x_b[r + 1], x2 = x_b[r + 2], x3 = x_b[r + 3];
            if (x0 == 0.0 && x1 == 0.0 && x2 == 0.0 && x3 == 0.0) {
                continue;
            }
            int32_t min_fnz = N;
            if (x0 != 0.0 && first_nz[r + 0] < min_fnz) min_fnz = first_nz[r + 0];
            if (x1 != 0.0 && first_nz[r + 1] < min_fnz) min_fnz = first_nz[r + 1];
            if (x2 != 0.0 && first_nz[r + 2] < min_fnz) min_fnz = first_nz[r + 2];
            if (x3 != 0.0 && first_nz[r + 3] < min_fnz) min_fnz = first_nz[r + 3];
            const int32_t c0 = min_fnz * 3;
            if (c0 >= dof_n) {
                continue;
            }
            const double* w0 = W + static_cast<size_t>(r + 0) * dof_n;
            const double* w1 = W + static_cast<size_t>(r + 1) * dof_n;
            const double* w2 = W + static_cast<size_t>(r + 2) * dof_n;
            const double* w3 = W + static_cast<size_t>(r + 3) * dof_n;
            const __m256d vx0 = _mm256_set1_pd(x0);
            const __m256d vx1 = _mm256_set1_pd(x1);
            const __m256d vx2 = _mm256_set1_pd(x2);
            const __m256d vx3 = _mm256_set1_pd(x3);
            int32_t c = c0;
            for (; c + 4 <= dof_n; c += 4) {
                __m256d vy = _mm256_loadu_pd(y_n + c);
                vy = _mm256_fnmadd_pd(vx0, _mm256_loadu_pd(w0 + c), vy);
                vy = _mm256_fnmadd_pd(vx1, _mm256_loadu_pd(w1 + c), vy);
                vy = _mm256_fnmadd_pd(vx2, _mm256_loadu_pd(w2 + c), vy);
                vy = _mm256_fnmadd_pd(vx3, _mm256_loadu_pd(w3 + c), vy);
                _mm256_storeu_pd(y_n + c, vy);
            }
            for (; c < dof_n; ++c) {
                y_n[c] -= x0 * w0[c] + x1 * w1[c] + x2 * w2[c] + x3 * w3[c];
            }
        }
        for (; r < dof_b; ++r) {
            const double xr = x_b[r];
            if (xr == 0.0) continue;
            const int32_t c0 = first_nz[r] * 3;
            if (c0 >= dof_n) continue;
            const double* wr = W + static_cast<size_t>(r) * dof_n;
            const __m256d vxr = _mm256_set1_pd(xr);
            int32_t c = c0;
            for (; c + 4 <= dof_n; c += 4) {
                _mm256_storeu_pd(y_n + c,
                                 _mm256_fnmadd_pd(vxr, _mm256_loadu_pd(wr + c), _mm256_loadu_pd(y_n + c)));
            }
            for (; c < dof_n; ++c) {
                y_n[c] -= xr * wr[c];
            }
        }
    }

    // 7. Backward solve L^T * x_n = y_n and store x_n -> x_out[0:dof_n].
    if (N > 0) {
        back_solve_nodes(sys, y_n);
        copy_doubles_avx(x_out->begin, y_n, dof_n);
    }
    return 1;
}

// Reworked replacement for StructuredSystem::EvalResiduals (0x141333b00).
DT_MS_ABI void dt_chain_eval_residuals(const StructuredSystem* sys,
                                       const RawVec<double>* x,
                                       const RawVec<double>* c_eff,
                                       RawVec<double>* g_out) {
    const int32_t M = sys->M;
    vec_resize_uninit(*g_out, static_cast<size_t>(M));
    if (M <= 0) {
        return;
    }

    const int32_t N = sys->N;
    const int32_t dof_n = sys->dof_n;
    const int32_t* r_node = sys->desc.row_node.begin;
    const double* J0 = sys->desc.row_J0.begin;
    const double* J1 = sys->desc.row_J1.begin;
    const int32_t* b_ptr = sys->desc.row_body_ptr.begin;
    const int32_t* b_idx = sys->desc.row_body_idx.begin;
    const double* b_jac = sys->desc.row_body_jac.begin;
    const double* x_ptr = x->begin;
    const double* xb_ptr = x_ptr + dof_n;
    const double* c_ptr = c_eff->begin;
    double* g_ptr = g_out->begin;

    for (int32_t r = 0; r < M; ++r) {
        const int32_t i = r_node[r];
        const double* j0 = J0 + static_cast<size_t>(r) * 3;
        const double* xn = x_ptr + static_cast<size_t>(i) * 3;
        double g = c_ptr[r] + j0[0] * xn[0] + j0[1] * xn[1] + j0[2] * xn[2];
        if (i + 1 < N) {
            const double* j1 = J1 + static_cast<size_t>(r) * 3;
            g += j1[0] * xn[3] + j1[1] * xn[4] + j1[2] * xn[5];
        }
        const int32_t p0 = b_ptr[r];
        const int32_t p1 = b_ptr[r + 1];
        for (int32_t p = p0; p < p1; ++p) {
            const double* jb = b_jac + static_cast<size_t>(p) * 6;
            const double* xb = xb_ptr + static_cast<size_t>(b_idx[p]) * 6;
            g += jb[0] * xb[0] + jb[1] * xb[1] + jb[2] * xb[2] +
                 jb[3] * xb[3] + jb[4] * xb[4] + jb[5] * xb[5];
        }
        g_ptr[r] = g;
    }
}

// Reworked replacement for StructuredSystem::EvalEnergy (0x141333e30).
// Multi-accumulator AVX2+FMA eliminating stock's 12 serial vaddsd per 4 nodes.
DT_MS_ABI double dt_chain_eval_energy(const StructuredSystem* sys,
                                      const RawVec<double>* x,
                                      const RawVec<double>* body_imp,
                                      const RawVec<double>* g) {
    const int32_t N = sys->N;
    const int32_t M = sys->M;
    const int32_t dof_n = sys->dof_n;
    const int32_t dof_b = sys->dof_b;
    const double* x_ptr = x->begin;
    const double* nmass = sys->node_mass.begin;

    // 1. Node kinetic term: 0.5 * sum_i m_i * ||x_n[i]||^2
    __m256d acc_n = _mm256_setzero_pd();
    int32_t i = 0;
    for (; i + 4 <= N; i += 4) {
        const double* xp = x_ptr + static_cast<size_t>(i) * 3;
        const __m256d vm = _mm256_loadu_pd(nmass + i);
        const __m256d sq = _mm256_set_pd(
            xp[9] * xp[9] + xp[10] * xp[10] + xp[11] * xp[11],
            xp[6] * xp[6] + xp[7] * xp[7] + xp[8] * xp[8],
            xp[3] * xp[3] + xp[4] * xp[4] + xp[5] * xp[5],
            xp[0] * xp[0] + xp[1] * xp[1] + xp[2] * xp[2]);
        acc_n = _mm256_fmadd_pd(vm, sq, acc_n);
    }
    double e_kin = hsum256(acc_n);
    for (; i < N; ++i) {
        const double* xp = x_ptr + static_cast<size_t>(i) * 3;
        e_kin += nmass[i] * (xp[0] * xp[0] + xp[1] * xp[1] + xp[2] * xp[2]);
    }

    // 2. Body kinetic term: 0.5 * sum_k x_b[k] * body_imp[k]
    if (dof_b > 0) {
        e_kin += dot_range_avx(x_ptr + dof_n, body_imp->begin, 0, dof_b);
    }

    // 3. Constraint energy: 0.5 * sum_r w_r * (is_uni[r] ? min(0, g[r])^2 : g[r]^2)
    double e_con = 0.0;
    if (M > 0) {
        const double* g_ptr = g->begin;
        const double* w_ptr = sys->row_weight.begin;
        const uint8_t* uni = sys->desc.row_is_unilateral.begin;
        const __m256d zero = _mm256_setzero_pd();
        __m256d acc_c = _mm256_setzero_pd();
        int32_t r = 0;
        for (; r + 4 <= M; r += 4) {
            __m256d vg = _mm256_loadu_pd(g_ptr + r);
            // Fast check: if all 4 are bilateral or all 4 are unilateral:
            const uint32_t u4 =
                static_cast<uint32_t>(uni[r]) |
                (static_cast<uint32_t>(uni[r + 1]) << 8) |
                (static_cast<uint32_t>(uni[r + 2]) << 16) |
                (static_cast<uint32_t>(uni[r + 3]) << 24);
            if (u4 == 0x01010101u) {
                vg = _mm256_min_pd(vg, zero);
            } else if (u4 != 0u) {
                __m256d vneg = _mm256_min_pd(vg, zero);
                // Blend per lane where uni[r+lane] != 0
                __m256i mask = _mm256_set_epi64x(
                    uni[r + 3] ? -1LL : 0LL,
                    uni[r + 2] ? -1LL : 0LL,
                    uni[r + 1] ? -1LL : 0LL,
                    uni[r + 0] ? -1LL : 0LL);
                vg = _mm256_blendv_pd(vg, vneg, _mm256_castsi256_pd(mask));
            }
            const __m256d vw = _mm256_loadu_pd(w_ptr + r);
            acc_c = _mm256_fmadd_pd(_mm256_mul_pd(vg, vg), vw, acc_c);
        }
        e_con = hsum256(acc_c);
        for (; r < M; ++r) {
            double gr = g_ptr[r];
            if (uni[r] != 0 && gr >= 0.0) {
                continue;
            }
            e_con += gr * gr * w_ptr[r];
        }
    }

    return 0.5 * (e_kin + e_con);
}

}  // extern "C"

namespace {

inline double clamp_d(double v, double lo, double hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline void sort_bp_insertion(Breakpoint* bp, int32_t lo, int32_t hi) noexcept {
    for (int32_t i = lo + 1; i < hi; ++i) {
        const Breakpoint cur = bp[i];
        int32_t j = i;
        while (j > lo && (cur.alpha < bp[j - 1].alpha ||
                          (cur.alpha == bp[j - 1].alpha && cur.row < bp[j - 1].row))) {
            bp[j] = bp[j - 1];
            --j;
        }
        bp[j] = cur;
    }
}

inline void bp_delta(const double* __restrict g_cur,
                     const double* __restrict g_trial,
                     const double* __restrict w_ptr,
                     int32_t r,
                     double& dA,
                     double& dB,
                     double& dAbs) noexcept {
    const double gc = g_cur[r];
    const double dg = g_trial[r] - gc;
    const double w = w_ptr[r];
    const double a = w * dg * dg;
    const double b = w * gc * dg;
    // Entering active set (g_cur > 0 -> dg < 0) adds (+a, +b); leaving (g_cur < 0 -> dg > 0) subtracts (-a, -b).
    if (dg < 0.0) {
        dA += a;
        dB += b;
    } else {
        dA -= a;
        dB -= b;
    }
    dAbs += a;
}

// Reworked AVX2 + O(K) Quickselect median-breakpoint exact 1D piecewise-quadratic line search.
// Replaces stock ExactLineSearch1D (0x141334250):
//   - Vectorizes kinetic & row Pass 1,
//   - Replaces O(K log K) std::sort with O(K) Quickselect partitioning when K > 24,
//   - Skips redundant Pass 2 full-M re-summation whenever incremental A has zero cancellation!
inline double exact_line_search_1d(StructuredSystem* sys,
                                   const RawVec<double>* x_cur,
                                   const RawVec<double>* imp_cur,
                                   const RawVec<double>* g_cur,
                                   const RawVec<double>* x_trial,
                                   const RawVec<double>* imp_trial,
                                   const RawVec<double>* g_trial) noexcept {
    __atomic_fetch_add(&dt_chain_state.line_search_calls, 1u, __ATOMIC_RELAXED);

    const int32_t N = sys->N;
    const int32_t M = sys->M;
    const int32_t dof_n = sys->dof_n;
    const int32_t dof_b = sys->dof_b;

    const double* xc = x_cur->begin;
    const double* xt = x_trial->begin;
    const double* nmass = sys->node_mass.begin;

    // 1. Node kinetic (A0, B0): A0 = sum m_i ||dx_i||^2, B0 = sum m_i (x_i . dx_i).
    __m256d va0 = _mm256_setzero_pd();
    __m256d vb0 = _mm256_setzero_pd();
    int32_t i = 0;
    for (; i + 4 <= N; i += 4) {
        const double* c0 = xc + static_cast<size_t>(i) * 3;
        const double* t0 = xt + static_cast<size_t>(i) * 3;
        const __m256d vm = _mm256_loadu_pd(nmass + i);
        double d2[4], xd[4];
        for (int k = 0; k < 4; ++k) {
            const double dx0 = t0[k * 3 + 0] - c0[k * 3 + 0];
            const double dx1 = t0[k * 3 + 1] - c0[k * 3 + 1];
            const double dx2 = t0[k * 3 + 2] - c0[k * 3 + 2];
            d2[k] = dx0 * dx0 + dx1 * dx1 + dx2 * dx2;
            xd[k] = c0[k * 3 + 0] * dx0 + c0[k * 3 + 1] * dx1 + c0[k * 3 + 2] * dx2;
        }
        va0 = _mm256_fmadd_pd(vm, _mm256_loadu_pd(d2), va0);
        vb0 = _mm256_fmadd_pd(vm, _mm256_loadu_pd(xd), vb0);
    }
    double A_base = hsum256(va0);
    double B_base = hsum256(vb0);
    for (; i < N; ++i) {
        const double* c0 = xc + static_cast<size_t>(i) * 3;
        const double* t0 = xt + static_cast<size_t>(i) * 3;
        const double dx0 = t0[0] - c0[0], dx1 = t0[1] - c0[1], dx2 = t0[2] - c0[2];
        const double m = nmass[i];
        A_base += m * (dx0 * dx0 + dx1 * dx1 + dx2 * dx2);
        B_base += m * (c0[0] * dx0 + c0[1] * dx1 + c0[2] * dx2);
    }

    // 2. Body kinetic (A0, B0).
    if (dof_b > 0) {
        const double* xbc = xc + dof_n;
        const double* xbt = xt + dof_n;
        const double* ic = imp_cur->begin;
        const double* it = imp_trial->begin;
        __m256d vba = _mm256_setzero_pd();
        __m256d vbb = _mm256_setzero_pd();
        int32_t k = 0;
        for (; k + 4 <= dof_b; k += 4) {
            const __m256d vx = _mm256_loadu_pd(xbc + k);
            const __m256d vdx = _mm256_sub_pd(_mm256_loadu_pd(xbt + k), vx);
            const __m256d vi = _mm256_loadu_pd(ic + k);
            const __m256d vdi = _mm256_sub_pd(_mm256_loadu_pd(it + k), vi);
            vba = _mm256_fmadd_pd(vdi, vdx, vba);
            vbb = _mm256_fmadd_pd(vi, vdx, _mm256_fmadd_pd(vx, vdi, vbb));
        }
        double ba = hsum256(vba);
        double bb = hsum256(vbb);
        for (; k < dof_b; ++k) {
            const double dx = xbt[k] - xbc[k];
            const double di = it[k] - ic[k];
            ba += di * dx;
            bb += ic[k] * dx + xbc[k] * di;
        }
        A_base += ba;
        B_base += 0.5 * bb;
    }

    // 3. Pass 1 over all M rows: compute initial (A, B) at alpha=0+ and collect interior breakpoints.
    vec_reserve_uninit(sys->line_search_bp, static_cast<size_t>(M));
    Breakpoint* bp = sys->line_search_bp.begin;
    int32_t K = 0;

    const double* gc_ptr = g_cur->begin;
    const double* gt_ptr = g_trial->begin;
    const double* w_ptr = sys->row_weight.begin;
    const uint8_t* uni = sys->desc.row_is_unilateral.begin;

    double A_cur = A_base;
    double B_cur = B_base;
    double A_abs = fabs_d(A_base);

    for (int32_t r = 0; r < M; ++r) {
        const double gc = gc_ptr[r];
        const double dg = gt_ptr[r] - gc;
        const uint8_t u = uni[r];
        if (u == 0 || gc < 0.0 || (gc == 0.0 && dg < 0.0)) {
            const double w = w_ptr[r];
            const double a = w * dg * dg;
            A_cur += a;
            B_cur += w * gc * dg;
            A_abs += a;
        }
        if (u != 0 && dg != 0.0) {
            const double t = -gc / dg;
            if (t > 0.0 && t < 1.0) {
                bp[K].alpha = t;
                bp[K].row = r;
                bp[K].pad = 0;
                ++K;
            }
        }
    }
    sys->line_search_bp.end = bp + K;

    // E'(0+) = B_cur >= 0 -> minimum is at alpha = 0 (strictly monotone convex 1D function).
    if (B_cur >= 0.0) {
        return 0.0;
    }

    // Fast path: zero interior breakpoints -> smooth quadratic on [0, 1].
    if (K == 0) {
        if (A_cur + B_cur <= 0.0) {
            return 1.0;
        }
        return (A_cur > 0.0) ? clamp_d(-B_cur / A_cur, 0.0, 1.0) : 1.0;
    }

    // 4. Locate exact optimal interval [alpha_lo, alpha_hi] in O(K) via Quickselect median-breakpoint search!
    double alpha_lo = 0.0;
    double alpha_hi = 1.0;
    int32_t lo = 0;
    int32_t hi = K;

    while (hi - lo > 24) {
        // Median-of-3 pivot on alpha for guaranteed O(K) expected time even on sorted/adversarial inputs.
        const int32_t mid = lo + ((hi - lo) >> 1);
        double a0 = bp[lo].alpha, a1 = bp[mid].alpha, a2 = bp[hi - 1].alpha;
        double piv = a1;
        if ((a0 <= a1 && a1 <= a2) || (a2 <= a1 && a1 <= a0)) piv = a1;
        else if ((a1 <= a0 && a0 <= a2) || (a2 <= a0 && a0 <= a1)) piv = a0;
        else piv = a2;

        // 3-way Dutch National Flag partition around piv: [lo, lt) < piv, [lt, gt) == piv, [gt, hi) > piv.
        int32_t lt = lo;
        int32_t idx = lo;
        int32_t gt = hi;
        while (idx < gt) {
            if (bp[idx].alpha < piv) {
                const Breakpoint tmp = bp[lt];
                bp[lt] = bp[idx];
                bp[idx] = tmp;
                ++lt;
                ++idx;
            } else if (bp[idx].alpha > piv) {
                --gt;
                const Breakpoint tmp = bp[idx];
                bp[idx] = bp[gt];
                bp[gt] = tmp;
            } else {
                ++idx;
            }
        }

        // Accumulate left partition (< piv) and test E'(piv) = (A_cur + dA_lt)*piv + (B_cur + dB_lt).
        double dA_lt = 0.0, dB_lt = 0.0, dAbs_lt = 0.0;
        for (int32_t k = lo; k < lt; ++k) {
            bp_delta(gc_ptr, gt_ptr, w_ptr, bp[k].row, dA_lt, dB_lt, dAbs_lt);
        }
        const double A_at_piv = A_cur + dA_lt;
        const double B_at_piv = B_cur + dB_lt;
        if (A_at_piv * piv + B_at_piv >= 0.0) {
            // Root lies in [alpha_lo, piv]! Discard [lt, hi).
            alpha_hi = piv;
            hi = lt;
        } else {
            // Root lies in [piv, alpha_hi]! Fold [lo, gt) into running prefix and discard it.
            double dA_eq = 0.0, dB_eq = 0.0, dAbs_eq = 0.0;
            for (int32_t k = lt; k < gt; ++k) {
                bp_delta(gc_ptr, gt_ptr, w_ptr, bp[k].row, dA_eq, dB_eq, dAbs_eq);
            }
            A_cur = A_at_piv + dA_eq;
            B_cur = B_at_piv + dB_eq;
            A_abs += dAbs_lt + dAbs_eq;
            alpha_lo = piv;
            lo = gt;
        }
    }

    // Finish small remainder [lo, hi) (<= 24 breakpoints) with insertion sort + exact linear walk.
    if (lo < hi) {
        sort_bp_insertion(bp, lo, hi);
        bool bracketed = false;
        for (int32_t k = lo; k < hi; ++k) {
            const double t = bp[k].alpha;
            if (A_cur * t + B_cur >= 0.0) {
                alpha_hi = t;
                bracketed = true;
                break;
            }
            alpha_lo = t;
            // Toggle all breakpoints at this exact alpha together.
            bp_delta(gc_ptr, gt_ptr, w_ptr, bp[k].row, A_cur, B_cur, A_abs);
            while (k + 1 < hi && bp[k + 1].alpha == t) {
                ++k;
                bp_delta(gc_ptr, gt_ptr, w_ptr, bp[k].row, A_cur, B_cur, A_abs);
            }
        }
        if (!bracketed) {
            if (A_cur * alpha_hi + B_cur < 0.0) {
                return alpha_hi;
            }
        }
    } else {
        if (A_cur * alpha_hi + B_cur < 0.0) {
            return alpha_hi;
        }
    }

    // 5. Cancellation-guarded Pass 2: skip full-M re-summation whenever incremental A is well-conditioned!
    if (A_cur > 0.0 && A_abs <= 16.0 * A_cur) {
        __atomic_fetch_add(&dt_chain_state.line_search_pass2_skipped, 1u, __ATOMIC_RELAXED);
        return clamp_d(-B_cur / A_cur, alpha_lo, alpha_hi);
    }

    // Fallback exact Pass 2 re-summation over M rows at alpha_mid (eliminates any rare cancellation).
    const double alpha_mid = 0.5 * (alpha_lo + alpha_hi);
    double A_ex = A_base;
    double B_ex = B_base;
    for (int32_t r = 0; r < M; ++r) {
        const double gc = gc_ptr[r];
        const double dg = gt_ptr[r] - gc;
        if (uni[r] == 0 || gc + alpha_mid * dg < 0.0) {
            const double w = w_ptr[r];
            A_ex += w * dg * dg;
            B_ex += w * gc * dg;
        }
    }
    return (A_ex > 0.0) ? clamp_d(-B_ex / A_ex, alpha_lo, alpha_hi) : alpha_hi;
}

inline void avx_lerp_inplace(double* __restrict cur,
                             const double* __restrict trial,
                             int32_t n,
                             double alpha) noexcept {
    const __m256d va = _mm256_set1_pd(alpha);
    int32_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m256d vc = _mm256_loadu_pd(cur + i);
        const __m256d vt = _mm256_loadu_pd(trial + i);
        _mm256_storeu_pd(cur + i, _mm256_fmadd_pd(va, _mm256_sub_pd(vt, vc), vc));
    }
    for (; i < n; ++i) {
        cur[i] += alpha * (trial[i] - cur[i]);
    }
}

}  // namespace

extern "C" {

// Full native replacement for StructuredSystem::SolveActiveSet (0x141334c60, caller 0x14130e284).
// Fixes:
//   1. Post-line-search active-set overshoot (derives next active set from cur_g(alpha*) instead of trial_g(1)).
//   2. Asymmetric active-row tolerance (adds conservative min(1e-6, 0.01*tol_abs) floor to kill 1e-8 chatter).
//   3. Fused AVX2 + O(K) Quickselect exact_line_search_1d with cancellation-guarded Pass 2 skip.
DT_MS_ABI ActiveSetResult* dt_chain_solve_active_set(ActiveSetResult* out,
                                                     StructuredSystem* sys,
                                                     const RawVec<double>* c_eff,
                                                     RawVec<double>* x_io,
                                                     RawVec<double>* body_imp_io,
                                                     RawVec<uint8_t>* inactive_io,
                                                     RawVec<double>* lambda_out,
                                                     double tol_abs,
                                                     int32_t max_iters) {
    __atomic_fetch_add(&dt_chain_state.active_set_calls, 1u, __ATOMIC_RELAXED);

    out->linear_solves = 0;
    out->refactor_count = 0;
    out->converged = 0;
    out->failed = 0;
    out->pad[0] = 0;
    out->pad[1] = 0;

    const int32_t M = sys->M;
    const int32_t dof_n = sys->dof_n;
    const int32_t dof_b = sys->dof_b;
    const int32_t dof_tot = dof_n + dof_b;

    // 1. Compute max_c = max_r |c_eff[r]| via AVX2 and set tolerances.
    double max_c = 0.0;
    if (M > 0) {
        const double* cp = c_eff->begin;
        const __m256d sign_mask = _mm256_set1_pd(-0.0);
        __m256d vmax = _mm256_setzero_pd();
        int32_t r = 0;
        for (; r + 4 <= M; r += 4) {
            vmax = _mm256_max_pd(vmax, _mm256_andnot_pd(sign_mask, _mm256_loadu_pd(cp + r)));
        }
        __m128d lo = _mm256_castpd256_pd128(vmax);
        __m128d hi = _mm256_extractf128_pd(vmax, 1);
        __m128d m2 = _mm_max_pd(lo, hi);
        max_c = _mm_cvtsd_f64(_mm_max_sd(m2, _mm_unpackhi_pd(m2, m2)));
        for (; r < M; ++r) {
            const double a = fabs_d(cp[r]);
            if (a > max_c) max_c = a;
        }
    }
    const double rel_tol = 1.0e-9 * max_c;
    sys->rel_tol = rel_tol;
    sys->abs_tol = tol_abs;

    // Conservative active-row floor kills 1e-8 boundary chatter while remaining 100x tighter than tol_abs.
    const double active_floor = (tol_abs * 0.01 < 1.0e-6) ? (tol_abs * 0.01) : 1.0e-6;
    const double active_tol = rel_tol + active_floor;
    const double inactive_tol = rel_tol + tol_abs;

    if (sys->has_bad_compliance != 0) {
        out->failed = 1;
        return out;
    }

    // 2. Zero initial primal state and evaluate baseline residuals & energy.
    vec_assign_zero(*x_io, static_cast<size_t>(dof_tot));
    vec_assign_zero(*body_imp_io, static_cast<size_t>(dof_b));
    dt_chain_eval_residuals(sys, x_io, c_eff, &sys->cur_g);
    double E_cur = dt_chain_eval_energy(sys, x_io, body_imp_io, &sys->cur_g);

    const uint8_t* is_uni = sys->desc.row_is_unilateral.begin;
    const int32_t* ineq_begin = sys->node_ineq_rows.begin;
    const int32_t* ineq_end = sys->node_ineq_rows.end;

    auto count_violations = [&](const uint8_t* act,
                                const double* g,
                                int32_t& out_cnt,
                                double& out_max) noexcept {
        int32_t cnt = 0;
        double mv = 0.0;
        for (const int32_t* p = ineq_begin; p != ineq_end; ++p) {
            const int32_t r = *p;
            const double gr = g[r];
            if (act[r] != 0) {
                if (gr > active_tol) {
                    ++cnt;
                    if (gr > mv) mv = gr;
                }
            } else {
                if (gr < -inactive_tol) {
                    ++cnt;
                    const double v = -gr;
                    if (v > mv) mv = v;
                }
            }
        }
        out_cnt = cnt;
        out_max = mv;
    };

    auto build_active_from_g = [&](RawVec<uint8_t>& dst, const double* g) noexcept {
        vec_reserve_uninit(dst, static_cast<size_t>(M));
        uint8_t* out_a = dst.begin;
        for (int32_t r = 0; r < M; ++r) {
            out_a[r] = (is_uni[r] != 0 && g[r] < 0.0) ? 1u : 0u;
        }
    };

    vec_reserve_uninit(sys->cur_active, static_cast<size_t>(M));
    vec_reserve_uninit(sys->next_active, static_cast<size_t>(M));

    // 3. Warm-start from previous inactive_io mask when size matches M.
    bool done = false;
    if (inactive_io->size() == static_cast<size_t>(M) && max_iters > 0) {
        const uint8_t* inact = inactive_io->begin;
        uint8_t* ca = sys->cur_active.begin;
        for (int32_t r = 0; r < M; ++r) {
            ca[r] = (is_uni[r] != 0 && inact[r] == 0) ? 1u : 0u;
        }
        const uint8_t ok = dt_chain_solve_active_linear(
            sys, &sys->cur_active, c_eff, &sys->trial_x, &sys->trial_body_imp, &out->refactor_count);
        out->linear_solves += 1;
        __atomic_fetch_add(&dt_chain_state.active_set_iters, 1u, __ATOMIC_RELAXED);
        if (ok == 0) {
            out->failed = 1;
            return out;
        }
        dt_chain_eval_residuals(sys, &sys->trial_x, c_eff, &sys->trial_g);
        const double E_trial = dt_chain_eval_energy(sys, &sys->trial_x, &sys->trial_body_imp, &sys->trial_g);
        if (E_trial < E_cur) {
            swap_raw_vec(*x_io, sys->trial_x);
            swap_raw_vec(*body_imp_io, sys->trial_body_imp);
            swap_raw_vec(sys->cur_g, sys->trial_g);
            E_cur = E_trial;
            int32_t vcnt = 0;
            double vmax = 0.0;
            count_violations(sys->cur_active.begin, sys->cur_g.begin, vcnt, vmax);
            if (vcnt == 0) {
                out->converged = 1;
                done = true;
            }
        }
    }

    // 4. Globalized PDAS (semismooth Newton + exact 1D line search).
    if (!done) {
        build_active_from_g(sys->cur_active, sys->cur_g.begin);
        bool need_ls = true;
        int32_t prev_viol_cnt = 0x7fffffff;
        double prev_max_viol = __builtin_inf();
        double prev_ls_E = __builtin_inf();

        while (out->linear_solves < max_iters) {
            if (sys->has_bad_compliance != 0) {
                out->failed = 1;
                return out;
            }
            const uint8_t ok = dt_chain_solve_active_linear(
                sys, &sys->cur_active, c_eff, &sys->trial_x, &sys->trial_body_imp, &out->refactor_count);
            out->linear_solves += 1;
            __atomic_fetch_add(&dt_chain_state.active_set_iters, 1u, __ATOMIC_RELAXED);
            if (ok == 0) {
                out->failed = 1;
                return out;
            }

            dt_chain_eval_residuals(sys, &sys->trial_x, c_eff, &sys->trial_g);

            int32_t viol_cnt = 0;
            double max_viol = 0.0;
            count_violations(sys->cur_active.begin, sys->trial_g.begin, viol_cnt, max_viol);
            if (viol_cnt == 0) {
                swap_raw_vec(*x_io, sys->trial_x);
                swap_raw_vec(*body_imp_io, sys->trial_body_imp);
                swap_raw_vec(sys->cur_g, sys->trial_g);
                out->converged = 1;
                break;
            }

            build_active_from_g(sys->next_active, sys->trial_g.begin);
            const bool improved = (viol_cnt < prev_viol_cnt) ||
                                  (viol_cnt == prev_viol_cnt && max_viol < prev_max_viol);

            if (!need_ls) {
                const double E_trial = dt_chain_eval_energy(
                    sys, &sys->trial_x, &sys->trial_body_imp, &sys->trial_g);
                if (E_trial < E_cur) {
                    swap_raw_vec(*x_io, sys->trial_x);
                    swap_raw_vec(*body_imp_io, sys->trial_body_imp);
                    swap_raw_vec(sys->cur_g, sys->trial_g);
                    E_cur = E_trial;
                    if (improved) {
                        swap_raw_vec(sys->cur_active, sys->next_active);
                        prev_viol_cnt = viol_cnt;
                        prev_max_viol = max_viol;
                    } else {
                        build_active_from_g(sys->cur_active, sys->cur_g.begin);
                        need_ls = true;
                        prev_viol_cnt = 0x7fffffff;
                        prev_max_viol = __builtin_inf();
                    }
                    continue;
                }
            }

            // Line-search globalization (need_ls == true OR full Newton step failed to decrease E).
            const double alpha = exact_line_search_1d(
                sys, x_io, body_imp_io, &sys->cur_g,
                &sys->trial_x, &sys->trial_body_imp, &sys->trial_g);

            if (alpha <= 0.0) {
                if (E_cur < prev_ls_E) {
                    prev_ls_E = E_cur;
                    build_active_from_g(sys->cur_active, sys->cur_g.begin);
                    need_ls = true;
                    prev_viol_cnt = 0x7fffffff;
                    prev_max_viol = __builtin_inf();
                    continue;
                }
                break;  // Line-search stall: return strictly monotone best iterate.
            }

            if (alpha >= 1.0 - 1.0e-12) {
                swap_raw_vec(*x_io, sys->trial_x);
                swap_raw_vec(*body_imp_io, sys->trial_body_imp);
                swap_raw_vec(sys->cur_g, sys->trial_g);
                E_cur = dt_chain_eval_energy(sys, x_io, body_imp_io, &sys->cur_g);
                prev_ls_E = E_cur;
                swap_raw_vec(sys->cur_active, sys->next_active);
            } else {
                avx_lerp_inplace(x_io->begin, sys->trial_x.begin, dof_tot, alpha);
                if (dof_b > 0) {
                    avx_lerp_inplace(body_imp_io->begin, sys->trial_body_imp.begin, dof_b, alpha);
                }
                avx_lerp_inplace(sys->cur_g.begin, sys->trial_g.begin, M, alpha);
                E_cur = dt_chain_eval_energy(sys, x_io, body_imp_io, &sys->cur_g);
                prev_ls_E = E_cur;

                // Derive next active set at the ACTUAL accepted point alpha*+ (fixes stock's stale trial_g(1) overshoot!).
                uint8_t* ca = sys->cur_active.begin;
                const double* cg = sys->cur_g.begin;
                const double* tg = sys->trial_g.begin;
                int32_t changed = 0;
                for (int32_t r = 0; r < M; ++r) {
                    if (is_uni[r] == 0) {
                        ca[r] = 0;
                        continue;
                    }
                    const double gr = cg[r];
                    const uint8_t a_new = (gr < 0.0 || (gr <= 1.0e-12 && tg[r] < gr)) ? 1u : 0u;
                    if (a_new != ca[r]) {
                        ++changed;
                        ca[r] = a_new;
                    }
                }
                if (changed == 0) {
                    swap_raw_vec(sys->cur_active, sys->next_active);
                }
            }

            need_ls = false;
            prev_viol_cnt = viol_cnt;
            prev_max_viol = max_viol;
        }
    }

    // 5. Recover exact multipliers & inactive_io mask (matches stock 0x141335180..0x141335274).
    vec_reserve_uninit(*lambda_out, static_cast<size_t>(M));
    vec_reserve_uninit(*inactive_io, static_cast<size_t>(M));
    if (M > 0) {
        const double* cg = sys->cur_g.begin;
        const double* w_ptr = sys->row_weight.begin;
        double* lam = lambda_out->begin;
        uint8_t* inact = inactive_io->begin;
        for (int32_t r = 0; r < M; ++r) {
            const double gr = cg[r];
            if (is_uni[r] == 0 || gr < 0.0) {
                lam[r] = -gr * w_ptr[r];
                inact[r] = 0u;
            } else {
                lam[r] = 0.0;
                inact[r] = 1u;
            }
        }
    }

    return out;
}

}  // extern "C"

}  // namespace dt_chain
