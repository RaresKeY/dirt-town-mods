// Host-side deterministic ASan+UBSan differential parity tests for the Gen-2 Staging 27267753
// tow-chain solver (4x4 block-tridiagonal factor/solve + 256-byte NodeContact stable sort).
#include "../src/gen2_solver.cpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

extern "C" {
void* dt_ptr_dt_gen2_stock_aligned_delete = nullptr;
uint8_t dt_gen2_vec_size_abi = 0u;

static size_t g_alloc_count = 0;
static size_t g_free_count = 0;
static int g_aligned_del_calls = 0;

DT_MS_ABI void* dt_chain_alloc(size_t bytes) {
    ++g_alloc_count;
    return std::malloc(bytes ? bytes : 1u);
}

DT_MS_ABI void dt_chain_free(void* ptr, size_t) {
    if (ptr != nullptr) {
        ++g_free_count;
    }
    std::free(ptr);
}

static DT_MS_ABI void mock_stock_aligned_delete(void* ptr, size_t, size_t) {
    ++g_aligned_del_calls;
    std::free(ptr);
}
}  // extern "C"

namespace {

using dt_chain::dt_gen2_sort_temp_free;
using dt_chain::Gen2NodeContactRaw;
using dt_chain::Gen2TempBuf;
using dt_chain::Mat4d;
using dt_chain::RawVec;
using dt_chain::Vec4d;

struct Rng {
    uint64_t state;
    explicit Rng(uint64_t seed) : state(seed) {}
    uint64_t next_u64() {
        uint64_t x = state;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        state = x;
        return x;
    }
    double uniform(double lo, double hi) {
        const double u = static_cast<double>(next_u64() >> 11) * (1.0 / 9007199254740992.0);
        return lo + (hi - lo) * u;
    }
};

template <typename T>
struct OwnedRawVec {
    RawVec<T> v{nullptr, nullptr, nullptr};

    OwnedRawVec() = default;
    ~OwnedRawVec() {
        if (v.begin != nullptr) {
            dt_chain_free(v.begin, v.capacity() * sizeof(T));
        }
    }
    OwnedRawVec(const OwnedRawVec&) = delete;
    OwnedRawVec& operator=(const OwnedRawVec&) = delete;
};

// Exact scalar reference matching Staging 27267753's stock 4x4 block-tridiagonal factorization.
bool ref_block4_factor(const std::vector<Mat4d>& diag,
                       const std::vector<Mat4d>& upper,
                       std::vector<Mat4d>& out_inv_diag,
                       std::vector<Mat4d>& out_upper_mult) {
    const size_t n = diag.size();
    out_inv_diag.resize(n);
    out_upper_mult.resize(n);
    if (n == 0) return true;

    double s[4][4];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            s[r][c] = diag[0].m[r * 4 + c];

    for (size_t i = 0; i < n; ++i) {
        double inv[4][4]{};
        for (int k = 0; k < 4; ++k) inv[k][k] = 1.0;

        for (int col = 0; col < 4; ++col) {
            int piv_row = col;
            double best = std::fabs(s[col][col]);
            for (int r = col + 1; r < 4; ++r) {
                const double a = std::fabs(s[r][col]);
                if (a > best) {
                    best = a;
                    piv_row = r;
                }
            }
            if (!(best > 1.0e-300)) {
                return false;
            }
            if (piv_row != col) {
                for (int c = 0; c < 4; ++c) {
                    std::swap(s[col][c], s[piv_row][c]);
                    std::swap(inv[col][c], inv[piv_row][c]);
                }
            }
            const double inv_piv = 1.0 / s[col][col];
            for (int c = 0; c < 4; ++c) {
                s[col][c] *= inv_piv;
                inv[col][c] *= inv_piv;
            }
            for (int r = 0; r < 4; ++r) {
                if (r == col) continue;
                const double f = s[r][col];
                if (f != 0.0) {
                    for (int c = 0; c < 4; ++c) {
                        s[r][c] -= f * s[col][c];
                        inv[r][c] -= f * inv[col][c];
                    }
                }
            }
        }

        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                out_inv_diag[i].m[r * 4 + c] = inv[r][c];

        if (i + 1 == n) return true;

        const Mat4d& u = upper[i];
        Mat4d m{};
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                double sum = 0.0;
                for (int k = 0; k < 4; ++k)
                    sum += inv[r][k] * u.m[k * 4 + c];
                m.m[r * 4 + c] = sum;
            }
        }
        out_upper_mult[i] = m;

        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                double utm = 0.0;
                for (int k = 0; k < 4; ++k)
                    utm += u.m[k * 4 + r] * m.m[k * 4 + c];
                s[r][c] = diag[i + 1].m[r * 4 + c] - utm;
            }
        }
    }
    return true;
}

// Exact scalar reference matching Staging 27267753's stock 4x4 block-tridiagonal solve.
void ref_block4_solve(const std::vector<Mat4d>& inv_diag,
                      const std::vector<Mat4d>& upper_mult,
                      const std::vector<Mat4d>& upper,
                      const std::vector<Vec4d>& rhs,
                      std::vector<Vec4d>& out_x,
                      std::vector<Vec4d>& scratch_y) {
    const size_t n = inv_diag.size();
    out_x.resize(n);
    scratch_y.resize(n);
    if (n == 0) return;

    Vec4d v = rhs[0];
    for (size_t i = 0; i < n; ++i) {
        Vec4d yi{};
        for (int r = 0; r < 4; ++r) {
            double sum = 0.0;
            for (int c = 0; c < 4; ++c)
                sum += inv_diag[i].m[r * 4 + c] * v.v[c];
            yi.v[r] = sum;
        }
        scratch_y[i] = yi;
        if (i + 1 == n) break;
        Vec4d next_v = rhs[i + 1];
        for (int c = 0; c < 4; ++c) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k)
                sum += upper[i].m[k * 4 + c] * yi.v[k];
            next_v.v[c] -= sum;
        }
        v = next_v;
    }

    out_x[n - 1] = scratch_y[n - 1];
    for (size_t i = n - 1; i > 0; --i) {
        const size_t idx = i - 1;
        for (int r = 0; r < 4; ++r) {
            double sum = 0.0;
            for (int c = 0; c < 4; ++c)
                sum += upper_mult[idx].m[r * 4 + c] * out_x[idx + 1].v[c];
            out_x[idx].v[r] = scratch_y[idx].v[r] - sum;
        }
    }
}

double residual_inf(const std::vector<Mat4d>& diag,
                    const std::vector<Mat4d>& upper,
                    const std::vector<Vec4d>& rhs,
                    const Vec4d* x) {
    const size_t n = diag.size();
    double max_res = 0.0;
    double max_rhs = 1.0;
    for (size_t i = 0; i < n; ++i) {
        for (int r = 0; r < 4; ++r) {
            double ax = 0.0;
            for (int c = 0; c < 4; ++c)
                ax += diag[i].m[r * 4 + c] * x[i].v[c];
            if (i > 0) {
                for (int c = 0; c < 4; ++c)
                    ax += upper[i - 1].m[c * 4 + r] * x[i - 1].v[c];
            }
            if (i + 1 < n) {
                for (int c = 0; c < 4; ++c)
                    ax += upper[i].m[r * 4 + c] * x[i + 1].v[c];
            }
            const double err = std::fabs(ax - rhs[i].v[r]);
            if (err > max_res) max_res = err;
            const double ar = std::fabs(rhs[i].v[r]);
            if (ar > max_rhs) max_rhs = ar;
        }
    }
    return max_res / max_rhs;
}

void verify_system_parity(const std::vector<Mat4d>& diag,
                          const std::vector<Mat4d>& upper,
                          const std::vector<std::vector<Vec4d>>& rhs_list,
                          double diff_tol,
                          double res_tol) {
    const size_t n = diag.size();
    RawVec<Mat4d> rv_diag{const_cast<Mat4d*>(diag.data()), const_cast<Mat4d*>(diag.data()) + n,
                          const_cast<Mat4d*>(diag.data()) + n};
    RawVec<Mat4d> rv_upper{const_cast<Mat4d*>(upper.data()), const_cast<Mat4d*>(upper.data()) + upper.size(),
                           const_cast<Mat4d*>(upper.data()) + upper.size()};
    OwnedRawVec<Mat4d> avx_inv;
    OwnedRawVec<Mat4d> avx_mult;

    std::vector<Mat4d> ref_inv, ref_mult;
    const bool ref_ok = ref_block4_factor(diag, upper, ref_inv, ref_mult);
    const uint8_t avx_ok = dt_gen2_block4_factor(&rv_diag, &rv_upper, &avx_inv.v, &avx_mult.v);
    assert((avx_ok != 0) == ref_ok);
    if (!ref_ok) return;

    assert(avx_inv.v.size() == n);
    assert(avx_mult.v.size() == n);

    for (size_t i = 0; i < n; ++i) {
        for (int k = 0; k < 16; ++k) {
            const double a = avx_inv.v.begin[i].m[k];
            const double b = ref_inv[i].m[k];
            const double scale = std::max(1.0, std::fabs(b));
            assert(std::isfinite(a));
            assert(std::fabs(a - b) <= diff_tol * scale);
        }
        if (i + 1 < n) {
            for (int k = 0; k < 16; ++k) {
                const double a = avx_mult.v.begin[i].m[k];
                const double b = ref_mult[i].m[k];
                const double scale = std::max(1.0, std::fabs(b));
                assert(std::isfinite(a));
                assert(std::fabs(a - b) <= diff_tol * scale);
            }
        }
    }

    OwnedRawVec<Vec4d> avx_x;
    OwnedRawVec<Vec4d> avx_y;
    for (const auto& rhs : rhs_list) {
        RawVec<Vec4d> rv_rhs{const_cast<Vec4d*>(rhs.data()), const_cast<Vec4d*>(rhs.data()) + rhs.size(),
                             const_cast<Vec4d*>(rhs.data()) + rhs.size()};
        std::vector<Vec4d> ref_x, ref_y;
        ref_block4_solve(ref_inv, ref_mult, upper, rhs, ref_x, ref_y);
        dt_gen2_block4_solve(&avx_inv.v, &avx_mult.v, &rv_upper, &rv_rhs, &avx_x.v, &avx_y.v);
        assert(avx_x.v.size() == n);
        assert(avx_y.v.size() == n);

        for (size_t i = 0; i < n; ++i) {
            for (int c = 0; c < 4; ++c) {
                const double ax = avx_x.v.begin[i].v[c];
                const double rx = ref_x[i].v[c];
                const double sx = std::max(1.0, std::fabs(rx));
                assert(std::isfinite(ax));
                assert(std::fabs(ax - rx) <= diff_tol * sx);

                const double ay = avx_y.v.begin[i].v[c];
                const double ry = ref_y[i].v[c];
                const double sy = std::max(1.0, std::fabs(ry));
                assert(std::isfinite(ay));
                assert(std::fabs(ay - ry) <= diff_tol * sy);
            }
        }

        if (n > 0) {
            const double res = residual_inf(diag, upper, rhs, avx_x.v.begin);
            assert(res <= res_tol);
        }
    }
}

void test_random_spd_chains() {
    Rng rng(0x123456789ABCDEF0ULL);
    const size_t sizes[] = {1, 2, 3, 4, 7, 16, 32, 64};
    for (size_t n : sizes) {
        std::vector<Mat4d> diag(n);
        std::vector<Mat4d> upper(n > 0 ? n - 1 : 0);
        for (size_t i = 0; i < n; ++i) {
            double tmp[4][4];
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    tmp[r][c] = rng.uniform(-1.0, 1.0);
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    double s = (r == c) ? 12.0 : 0.0;
                    for (int k = 0; k < 4; ++k) s += tmp[k][r] * tmp[k][c];
                    diag[i].m[r * 4 + c] = s;
                }
            }
        }
        for (size_t i = 0; i + 1 < n; ++i) {
            for (int k = 0; k < 16; ++k) upper[i].m[k] = rng.uniform(-0.8, 0.8);
        }

        std::vector<std::vector<Vec4d>> rhss;
        // Dense RHS
        {
            std::vector<Vec4d> b(n);
            for (size_t i = 0; i < n; ++i)
                for (int c = 0; c < 4; ++c)
                    b[i].v[c] = rng.uniform(-50.0, 50.0);
            rhss.push_back(b);
        }
        // Sparse leading-zero Schur column RHS
        {
            std::vector<Vec4d> b(n);
            std::memset(b.data(), 0, n * sizeof(Vec4d));
            const size_t hot = n - 1;
            b[hot].v[0] = 3.5;
            b[hot].v[2] = -1.25;
            rhss.push_back(b);
        }
        // Mid-chain single-block RHS
        {
            std::vector<Vec4d> b(n);
            std::memset(b.data(), 0, n * sizeof(Vec4d));
            const size_t hot = n / 2;
            b[hot].v[1] = 2.0;
            b[hot].v[3] = -0.5;
            rhss.push_back(b);
        }
        // All-zero RHS (with negative zero lane)
        {
            std::vector<Vec4d> b(n);
            std::memset(b.data(), 0, n * sizeof(Vec4d));
            b[0].v[1] = -0.0;
            rhss.push_back(b);
        }

        verify_system_parity(diag, upper, rhss, 1.0e-12, 1.0e-11);
    }
}

void test_indefinite_mixed_kkt_and_slack_edges() {
    Rng rng(0xFEEDFACECAFEBEEFULL);
    const size_t sizes[] = {1, 2, 5, 16, 48, 64};
    for (size_t n : sizes) {
        for (int mode = 0; mode < 3; ++mode) {
            // mode 0: all taut indefinite KKT; mode 1: alternating slack & taut; mode 2: all slack
            std::vector<Mat4d> diag(n);
            std::vector<Mat4d> upper(n > 0 ? n - 1 : 0);
            for (size_t i = 0; i < n; ++i) {
                std::memset(&diag[i], 0, sizeof(Mat4d));
                const bool slack = (mode == 2) || (mode == 1 && (i % 2 == 0));
                // SPD 3x3 mass + geometric stiffness top-left
                double a[3][3];
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        a[r][c] = rng.uniform(-0.5, 0.5);
                for (int r = 0; r < 3; ++r) {
                    for (int c = 0; c < 3; ++c) {
                        double s = (r == c) ? 4.0 : 0.0;
                        for (int k = 0; k < 3; ++k) s += a[k][r] * a[k][c];
                        diag[i].m[r * 4 + c] = s;
                    }
                }
                if (slack) {
                    diag[i].m[15] = -1.0;  // Exact decoupled 3x3 + (-1) block
                } else {
                    double ux = rng.uniform(-1.0, 1.0);
                    double uy = rng.uniform(-1.0, 1.0);
                    double uz = rng.uniform(-1.0, 1.0);
                    const double len = std::sqrt(ux * ux + uy * uy + uz * uz + 1.0e-6);
                    ux /= len; uy /= len; uz /= len;
                    diag[i].m[3] = diag[i].m[12] = ux;
                    diag[i].m[7] = diag[i].m[13] = uy;
                    diag[i].m[11] = diag[i].m[14] = uz;
                    diag[i].m[15] = -1.0e-4;  // Indefinite saddle-point compliance
                }
            }
            for (size_t i = 0; i + 1 < n; ++i) {
                std::memset(&upper[i], 0, sizeof(Mat4d));
                const bool slack = (mode == 2) || (mode == 1 && (i % 2 == 0));
                if (!slack) {
                    // Coupling between node i and node i+1 (symmetric stiffness + tension row/col)
                    for (int r = 0; r < 3; ++r) {
                        upper[i].m[r * 4 + r] = -0.35;
                    }
                    upper[i].m[12] = -0.6;
                    upper[i].m[13] = 0.5;
                    upper[i].m[14] = -0.6244998;
                }
            }

            std::vector<Vec4d> b(n);
            for (size_t i = 0; i < n; ++i)
                for (int c = 0; c < 4; ++c)
                    b[i].v[c] = rng.uniform(-10.0, 10.0);

            verify_system_parity(diag, upper, {b}, 1.0e-10, 1.0e-9);
        }
    }
}

void test_singular_near_singular_and_empty_edge_cases() {
    // 1. N == 0: safe no-op without null dereference.
    {
        RawVec<Mat4d> empty_m{nullptr, nullptr, nullptr};
        RawVec<Vec4d> empty_v{nullptr, nullptr, nullptr};
        OwnedRawVec<Mat4d> inv, mult;
        OwnedRawVec<Vec4d> x, y;
        assert(dt_gen2_block4_factor(&empty_m, &empty_m, &inv.v, &mult.v) == 1u);
        assert(inv.v.size() == 0 && mult.v.size() == 0);
        dt_gen2_block4_solve(&inv.v, &mult.v, &empty_m, &empty_v, &x.v, &y.v);
        assert(x.v.size() == 0 && y.v.size() == 0);
    }

    // 2. Exact singular 4x4, singular 3x3+1 (top-left or [3][3]==0), sub-1e-300, and NaN.
    const double bad_pivots[] = {0.0, 1.0e-305, -1.0e-302, std::numeric_limits<double>::quiet_NaN()};
    for (double bp : bad_pivots) {
        // 3x3+1 with bad [3][3]
        std::vector<Mat4d> diag(1);
        std::memset(&diag[0], 0, sizeof(Mat4d));
        diag[0].m[0] = 2.0; diag[0].m[5] = 3.0; diag[0].m[10] = 4.0; diag[0].m[15] = bp;
        verify_system_parity(diag, {}, {}, 1.0e-12, 1.0e-12);

        // 3x3+1 with bad [1][1]
        std::memset(&diag[0], 0, sizeof(Mat4d));
        diag[0].m[0] = 2.0; diag[0].m[5] = bp; diag[0].m[10] = 4.0; diag[0].m[15] = -1.0;
        verify_system_parity(diag, {}, {}, 1.0e-12, 1.0e-12);

        // Dense 4x4 with dependent rows
        std::memset(&diag[0], 0, sizeof(Mat4d));
        diag[0].m[0] = 1.0; diag[0].m[3] = 1.0;
        diag[0].m[4] = 1.0; diag[0].m[7] = 1.0;
        diag[0].m[10] = 2.0; diag[0].m[15] = bp;
        verify_system_parity(diag, {}, {}, 1.0e-12, 1.0e-12);
    }

    // 3. Near-singular 1e-250 pivot with exact zeros in other rows (must NOT produce 0*Inf=NaN!).
    {
        std::vector<Mat4d> diag(1);
        std::memset(&diag[0], 0, sizeof(Mat4d));
        diag[0].m[0] = 1.0e-250;
        diag[0].m[5] = 2.0;
        diag[0].m[10] = 3.0;
        diag[0].m[12] = 0.0;
        diag[0].m[13] = 1.0;
        diag[0].m[15] = 4.0;
        std::vector<Vec4d> rhs(1);
        rhs[0] = {{1.0e-250, 2.0, 3.0, 5.0}};
        verify_system_parity(diag, {}, {rhs}, 1.0e-12, 1.0e-12);
    }

    // 4. Vector growth, shrink, and reuse across varying N under ASan leak check.
    {
        const size_t alloc_before = g_alloc_count;
        const size_t free_before = g_free_count;
        {
            OwnedRawVec<Mat4d> inv, mult;
            OwnedRawVec<Vec4d> x, y;
            const size_t seq[] = {0, 1, 5, 32, 7, 64, 2, 19, 0};
            for (size_t n : seq) {
                std::vector<Mat4d> diag(n);
                std::vector<Mat4d> upper(n > 0 ? n - 1 : 0);
                std::vector<Vec4d> rhs(n);
                for (size_t i = 0; i < n; ++i) {
                    std::memset(&diag[i], 0, sizeof(Mat4d));
                    diag[i].m[0] = 5.0; diag[i].m[5] = 6.0; diag[i].m[10] = 7.0; diag[i].m[15] = -1.0;
                    rhs[i] = {{1.0, 2.0, 3.0, -4.0}};
                }
                for (size_t i = 0; i + 1 < n; ++i) {
                    std::memset(&upper[i], 0, sizeof(Mat4d));
                    upper[i].m[0] = -0.5; upper[i].m[5] = -0.5; upper[i].m[10] = -0.5;
                }
                RawVec<Mat4d> rv_d{diag.data(), diag.data() + n, diag.data() + n};
                RawVec<Mat4d> rv_u{upper.data(), upper.data() + upper.size(), upper.data() + upper.size()};
                RawVec<Vec4d> rv_r{rhs.data(), rhs.data() + n, rhs.data() + n};
                assert(dt_gen2_block4_factor(&rv_d, &rv_u, &inv.v, &mult.v) == 1u);
                assert(inv.v.size() == n && mult.v.size() == n);
                dt_gen2_block4_solve(&inv.v, &mult.v, &rv_u, &rv_r, &x.v, &y.v);
                assert(x.v.size() == n && y.v.size() == n);
                if (n > 0) {
                    assert(residual_inf(diag, upper, rhs, x.v.begin) < 1.0e-12);
                }
            }
        }
        assert(g_alloc_count - alloc_before == g_free_count - free_before);
    }
}

void test_gen2_node_contact_sort() {
    // 1. Temp buffer bypass & aligned-delete skip.
    {
        Gen2TempBuf tb{999, 999, reinterpret_cast<void*>(0x1234)};
        dt_gen2_skip_sort_temp_buf(&tb, nullptr, 42);
        assert(tb.orig_len == 42);
        assert(tb.len == 0);
        assert(tb.buf == nullptr);

        dt_ptr_dt_gen2_stock_aligned_delete = reinterpret_cast<void*>(&mock_stock_aligned_delete);
        g_aligned_del_calls = 0;
        dt_gen2_sort_temp_free(nullptr, 0, 32);
        assert(g_aligned_del_calls == 0);
        void* p = std::malloc(64);
        dt_gen2_sort_temp_free(p, 64, 32);
        assert(g_aligned_del_calls == 1);
    }

    // 2. Exhaustive stability & 256-byte payload preservation across all sort size tiers.
    const size_t sizes[] = {0, 1, 2, 3, 7, 24, 25, 64, 300, 512, 513, 1400};
    Rng rng(0xBADC0FFEE0DDF00DULL);
    for (size_t n : sizes) {
        for (int pattern = 0; pattern < 4; ++pattern) {
            std::vector<Gen2NodeContactRaw> arr(n);
            for (size_t i = 0; i < n; ++i) {
                std::memset(&arr[i], 0, sizeof(Gen2NodeContactRaw));
                arr[i].node_idx = static_cast<int32_t>(i);
                if (pattern == 0) {
                    arr[i].gap = static_cast<double>(static_cast<int32_t>(rng.next_u64() % 31u) - 15) * 0.125;
                } else if (pattern == 1) {
                    arr[i].gap = 0.25;  // All equal
                } else if (pattern == 2) {
                    arr[i].gap = -static_cast<double>(i);  // Strictly reverse
                } else {
                    arr[i].gap = static_cast<double>(i / 3u) * 0.5;  // Already sorted with ties
                }
                arr[i].rest[0] = static_cast<uint8_t>(i & 0xFFu);
                arr[i].rest[120] = static_cast<uint8_t>((i * 13u + 7u) & 0xFFu);
                arr[i].rest[0xEF] = static_cast<uint8_t>((i * 29u + 3u) & 0xFFu);
            }

            std::vector<Gen2NodeContactRaw> expected = arr;
            std::stable_sort(expected.begin(), expected.end(),
                             [](const Gen2NodeContactRaw& a, const Gen2NodeContactRaw& b) {
                                 return a.gap < b.gap;
                             });

            dt_gen2_sort_node_contacts(arr.data(), arr.data() + arr.size());

            for (size_t i = 0; i < n; ++i) {
                assert(std::memcmp(&arr[i], &expected[i], sizeof(Gen2NodeContactRaw)) == 0);
            }
        }
    }
}

void test_gen2_vec_size_abi() {
    // Build 27601761 stores RawVec<T> as {data, size, cap} where size/cap are element counts.
    struct ScopedAbi {
        uint8_t prev;
        explicit ScopedAbi(uint8_t v) : prev(dt_gen2_vec_size_abi) { dt_gen2_vec_size_abi = v; }
        ~ScopedAbi() { dt_gen2_vec_size_abi = prev; }
    } scoped(1u);

    constexpr size_t n = 4u;
    std::vector<Mat4d> diag(n), upper(n - 1u);
    std::vector<Vec4d> rhs(n);
    for (size_t i = 0; i < n; ++i) {
        std::memset(&diag[i], 0, sizeof(Mat4d));
        diag[i].m[0] = 5.0; diag[i].m[5] = 6.0; diag[i].m[10] = 7.0; diag[i].m[15] = -2.0;
        rhs[i] = {{1.0 + static_cast<double>(i), -0.5, 2.0, -3.0}};
    }
    for (size_t i = 0; i + 1u < n; ++i) {
        std::memset(&upper[i], 0, sizeof(Mat4d));
        upper[i].m[0] = -0.25; upper[i].m[5] = -0.25; upper[i].m[10] = -0.25;
    }

    auto as_size_vec = [](auto& v) {
        using T = typename std::remove_reference_t<decltype(v)>::value_type;
        RawVec<T> rv{};
        rv.begin = v.data();
        rv.end = reinterpret_cast<T*>(static_cast<uintptr_t>(v.size()));
        rv.cap = reinterpret_cast<T*>(static_cast<uintptr_t>(v.capacity()));
        return rv;
    };

    RawVec<Mat4d> rv_d = as_size_vec(diag);
    RawVec<Mat4d> rv_u = as_size_vec(upper);
    RawVec<Vec4d> rv_r = as_size_vec(rhs);
    RawVec<Mat4d> inv{}, mult{};
    RawVec<Vec4d> x{}, y{};
    assert(dt_gen2_block4_factor(&rv_d, &rv_u, &inv, &mult) == 1u);
    assert(reinterpret_cast<uintptr_t>(inv.end) == n && reinterpret_cast<uintptr_t>(inv.cap) >= n);
    assert(reinterpret_cast<uintptr_t>(mult.end) == n && reinterpret_cast<uintptr_t>(mult.cap) >= n);
    dt_gen2_block4_solve(&inv, &mult, &rv_u, &rv_r, &x, &y);
    assert(reinterpret_cast<uintptr_t>(x.end) == n && reinterpret_cast<uintptr_t>(x.cap) >= n);
    assert(reinterpret_cast<uintptr_t>(y.end) == n && reinterpret_cast<uintptr_t>(y.cap) >= n);
    assert(residual_inf(diag, upper, rhs, x.begin) < 1.0e-12);

    // Free allocations made through dt_chain_alloc cleanly under ASan.
    dt_chain_free(inv.begin, 0);
    dt_chain_free(mult.begin, 0);
    dt_chain_free(x.begin, 0);
    dt_chain_free(y.begin, 0);

    // Verify sort continues to take (begin, end) pointers when dt_gen2_vec_size_abi == 1.
    std::vector<Gen2NodeContactRaw> arr(5u);
    const double gaps[5] = {2.0, -1.0, 0.5, -1.0, 0.0};
    for (size_t i = 0; i < arr.size(); ++i) {
        std::memset(&arr[i], 0, sizeof(Gen2NodeContactRaw));
        arr[i].node_idx = static_cast<int32_t>(i);
        arr[i].gap = gaps[i];
    }
    dt_gen2_sort_node_contacts(arr.data(), arr.data() + arr.size());
    assert(arr[0].gap == -1.0 && arr[0].node_idx == 1);
    assert(arr[1].gap == -1.0 && arr[1].node_idx == 3);
    assert(arr[2].gap == 0.0 && arr[3].gap == 0.5 && arr[4].gap == 2.0);
}

void test_gen2_loaded_multichain_reload_and_handoff() {
    // Exercise loaded multi-chain sequences across BOTH RawVec ABIs (0: <=27489676, 1: >=27535554),
    // simulating steady tow load -> save/reload with stale NaN-poisoned buffers -> co-op handoff
    // (shown-to-solved shock & solved-to-shown release), checking exact stock-reference parity.
    Rng rng(0x5A17C00BEEF00123ULL);
    for (uint8_t abi = 0u; abi <= 1u; ++abi) {
        const uint8_t prev_abi = dt_gen2_vec_size_abi;
        dt_gen2_vec_size_abi = abi;
        const size_t alloc_before = g_alloc_count;
        const size_t free_before = g_free_count;

        struct ChainBufs {
            RawVec<Mat4d> inv{};
            RawVec<Mat4d> mult{};
            RawVec<Vec4d> x{};
            RawVec<Vec4d> y{};
        };
        ChainBufs chains[3]{};
        const size_t lengths[3] = {8u, 24u, 48u};

        auto pack_vec = [&](auto& vec) {
            using T = typename std::remove_reference_t<decltype(vec)>::value_type;
            RawVec<T> rv{};
            rv.begin = vec.data();
            if (abi == 0u) {
                rv.end = vec.data() + vec.size();
                rv.cap = vec.data() + vec.capacity();
            } else {
                rv.end = reinterpret_cast<T*>(static_cast<uintptr_t>(vec.size()));
                rv.cap = reinterpret_cast<T*>(static_cast<uintptr_t>(vec.capacity()));
            }
            return rv;
        };

        // Phases: 0=steady loaded, 1=save/reload (poison old buffers with NaN!), 2=handoff slack->taut shock, 3=taut->slack release
        for (int phase = 0; phase < 4; ++phase) {
            if (phase == 1) {
                const double qnan = std::numeric_limits<double>::quiet_NaN();
                for (int c = 0; c < 3; ++c) {
                    const size_t cap = abi ? reinterpret_cast<uintptr_t>(chains[c].inv.cap) : chains[c].inv.capacity();
                    for (size_t i = 0; i < cap; ++i) {
                        for (int k = 0; k < 16; ++k) {
                            chains[c].inv.begin[i].m[k] = qnan;
                            chains[c].mult.begin[i].m[k] = qnan;
                        }
                    }
                    const size_t xcap = abi ? reinterpret_cast<uintptr_t>(chains[c].x.cap) : chains[c].x.capacity();
                    for (size_t i = 0; i < xcap; ++i) {
                        for (int k = 0; k < 4; ++k) {
                            chains[c].x.begin[i].v[k] = qnan;
                            chains[c].y.begin[i].v[k] = qnan;
                        }
                    }
                }
            }

            for (int c = 0; c < 3; ++c) {
                const size_t n = lengths[c];
                std::vector<Mat4d> diag(n), upper(n - 1u);
                std::vector<Vec4d> rhs(n);
                const bool taut = (phase == 0 || phase == 2);
                const double force_scale = (phase == 2) ? 80.0 : (phase == 3 ? 0.5 : 15.0);

                for (size_t i = 0; i < n; ++i) {
                    std::memset(&diag[i], 0, sizeof(Mat4d));
                    diag[i].m[0] = 6.0 + 0.1 * static_cast<double>(c);
                    diag[i].m[5] = 7.0;
                    diag[i].m[10] = 8.0;
                    if (taut) {
                        diag[i].m[3] = diag[i].m[12] = 0.8;
                        diag[i].m[7] = diag[i].m[13] = -0.6;
                        diag[i].m[15] = -1.0e-3;
                    } else {
                        diag[i].m[15] = -1.0;
                    }
                    for (int k = 0; k < 4; ++k)
                        rhs[i].v[k] = rng.uniform(-force_scale, force_scale);
                }
                for (size_t i = 0; i + 1u < n; ++i) {
                    std::memset(&upper[i], 0, sizeof(Mat4d));
                    if (taut) {
                        upper[i].m[0] = upper[i].m[5] = upper[i].m[10] = -0.45;
                        upper[i].m[12] = -0.7;
                        upper[i].m[13] = 0.5;
                    }
                }

                std::vector<Mat4d> ref_inv, ref_mult;
                std::vector<Vec4d> ref_x, ref_y;
                assert(ref_block4_factor(diag, upper, ref_inv, ref_mult));
                ref_block4_solve(ref_inv, ref_mult, upper, rhs, ref_x, ref_y);

                RawVec<Mat4d> rv_d = pack_vec(diag);
                RawVec<Mat4d> rv_u = pack_vec(upper);
                RawVec<Vec4d> rv_r = pack_vec(rhs);
                assert(dt_gen2_block4_factor(&rv_d, &rv_u, &chains[c].inv, &chains[c].mult) == 1u);
                dt_gen2_block4_solve(&chains[c].inv, &chains[c].mult, &rv_u, &rv_r, &chains[c].x, &chains[c].y);

                const size_t got_n = abi ? reinterpret_cast<uintptr_t>(chains[c].x.end) : chains[c].x.size();
                assert(got_n == n);
                for (size_t i = 0; i < n; ++i) {
                    for (int k = 0; k < 4; ++k) {
                        const double ax = chains[c].x.begin[i].v[k];
                        const double rx = ref_x[i].v[k];
                        assert(std::isfinite(ax));
                        assert(std::fabs(ax - rx) <= 1.0e-9 * std::max(1.0, std::fabs(rx)));
                    }
                }
                assert(residual_inf(diag, upper, rhs, chains[c].x.begin) < 1.0e-9);
            }
        }

        for (int c = 0; c < 3; ++c) {
            dt_chain_free(chains[c].inv.begin, 0);
            dt_chain_free(chains[c].mult.begin, 0);
            dt_chain_free(chains[c].x.begin, 0);
            dt_chain_free(chains[c].y.begin, 0);
        }
        assert(g_alloc_count - alloc_before == g_free_count - free_before);
        dt_gen2_vec_size_abi = prev_abi;
    }
}

}  // namespace

int main() {
    test_random_spd_chains();
    test_indefinite_mixed_kkt_and_slack_edges();
    test_singular_near_singular_and_empty_edge_cases();
    test_gen2_node_contact_sort();
    test_gen2_vec_size_abi();
    test_gen2_loaded_multichain_reload_and_handoff();
    std::printf("ALL tow_optimization Gen-2 ASan+UBSan differential tests PASSED.\n");
    return 0;
}
