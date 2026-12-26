/* Host ASan+UBSan differential regression tests for integrated Gen-1 tow & winch solver
 * under loaded multi-chain fixtures, save/reload cache_epoch invalidation (SchurCacheSlot
 * & LineGateSlot), and co-op ownership handoff (shown-to-solved / solved-to-shown).
 *
 * Links structured_solver.cpp and contact_and_pipeline.cpp as separate translation units
 * matching the freestanding Win64 DLL layout.
 */

#include "chain_types.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
alignas(64) static dt_chain::ChainRuntimeState g_chain_state{};
dt_chain::ChainRuntimeState* dt_chain_state_ptr = &g_chain_state;

static size_t g_alloc_count = 0;
static size_t g_free_count = 0;

DT_MS_ABI void* dt_chain_alloc(size_t bytes) {
    ++g_alloc_count;
    return std::malloc(bytes ? bytes : 1u);
}

DT_MS_ABI void dt_chain_free(void* ptr, size_t) {
    if (ptr != nullptr)
        ++g_free_count;
    std::free(ptr);
}

DT_MS_ABI dt_chain::DVec3* dt_stock_proxy_get_support(
    dt_chain::DVec3* out, const dt_chain::WrapShapeProxy*, const dt_chain::DVec3*) {
    if (out) *out = {{0.0, 0.0, 0.0, 0.0}};
    return out;
}

DT_MS_ABI uint8_t dt_stock_closest_point(
    const void*, const dt_chain::RawVec<dt_chain::DVec3>*,
    const dt_chain::Vec4f*, const dt_chain::Vec4f*,
    const dt_chain::DVec3*, dt_chain::DVec3*) {
    return 1u;
}

DT_MS_ABI uint8_t dt_stock_build_and_solve(void*, void* line_raw) {
    auto* line = static_cast<uint8_t*>(line_raw);
    const size_t ld = dt_chain_state.line_tail_delta;
    *reinterpret_cast<int32_t*>(line + 0xbb0 + ld) += 1;
    return 1u;
}

DT_MS_ABI uint8_t dt_stock_solve_velocity_constraint(void*, void*) { return 1u; }

DT_MS_ABI void dt_chain_build_base(dt_chain::StructuredSystem* sys, dt_chain::ProblemDesc* desc);
DT_MS_ABI uint8_t dt_chain_factor_active(dt_chain::StructuredSystem* sys,
                                         const dt_chain::RawVec<uint8_t>* active,
                                         int32_t start_node);
DT_MS_ABI uint8_t dt_chain_solve_active_linear(dt_chain::StructuredSystem* sys,
                                               const dt_chain::RawVec<uint8_t>* active,
                                               const dt_chain::RawVec<double>* c_eff,
                                               dt_chain::RawVec<double>* x_out,
                                               dt_chain::RawVec<double>* body_imp_out,
                                               int32_t* refactor_count_io);
DT_MS_ABI void dt_chain_eval_residuals(const dt_chain::StructuredSystem* sys,
                                       const dt_chain::RawVec<double>* x,
                                       const dt_chain::RawVec<double>* c_eff,
                                       dt_chain::RawVec<double>* g_out);
DT_MS_ABI double dt_chain_eval_energy(const dt_chain::StructuredSystem* sys,
                                      const dt_chain::RawVec<double>* x,
                                      const dt_chain::RawVec<double>* body_imp,
                                      const dt_chain::RawVec<double>* g);
DT_MS_ABI dt_chain::ActiveSetResult* dt_chain_solve_active_set(
    dt_chain::ActiveSetResult* out,
    dt_chain::StructuredSystem* sys,
    const dt_chain::RawVec<double>* c_eff,
    dt_chain::RawVec<double>* x_io,
    dt_chain::RawVec<double>* body_imp_io,
    dt_chain::RawVec<uint8_t>* inactive_io,
    dt_chain::RawVec<double>* lambda_out,
    double tol_abs,
    int32_t max_iters);
DT_MS_ABI uint8_t dt_chain_build_and_solve_gate(void* tow, void* line_raw);
}  // extern "C"

namespace {

using namespace dt_chain;

template <typename T>
void free_vec(RawVec<T>& v) {
    if (v.begin) {
        dt_chain_free(v.begin, v.capacity() * sizeof(T));
        v = {nullptr, nullptr, nullptr};
    }
}

void destroy_problem_desc(ProblemDesc& d) {
    free_vec(d.node_inv_mass);
    free_vec(d.body_inv_inertia_6x6);
    free_vec(d.row_node);
    free_vec(d.row_J0);
    free_vec(d.row_J1);
    free_vec(d.row_compliance);
    free_vec(d.row_is_unilateral);
    free_vec(d.row_body_ptr);
    free_vec(d.row_body_idx);
    free_vec(d.row_body_jac);
}

void destroy_structured_system(StructuredSystem& s) {
    destroy_problem_desc(s.desc);
    free_vec(s.node_mass);
    free_vec(s.row_weight);
    free_vec(s.node_ineq_ptr);
    free_vec(s.node_ineq_rows);
    free_vec(s.D_base);
    free_vec(s.L_base);
    free_vec(s.B_base);
    free_vec(s.C_base);
    free_vec(s.L_diag);
    free_vec(s.L_sub);
    free_vec(s.B_active);
    free_vec(s.C_active);
    free_vec(s.S_schur);
    free_vec(s.W_trans);
    free_vec(s.A_body_lu);
    free_vec(s.first_nz_node);
    free_vec(s.body_lu_piv);
    free_vec(s.csr_cursor);
    free_vec(s.cached_active);
    free_vec(s.cur_active);
    free_vec(s.next_active);
    free_vec(s.trial_x);
    free_vec(s.trial_body_imp);
    free_vec(s.cur_g);
    free_vec(s.trial_g);
    free_vec(s.solve_y_n);
    free_vec(s.solve_f_b);
    free_vec(s.solve_r_b);
    free_vec(s.solve_x_b);
    free_vec(s.line_search_bp);
}

template <typename T>
void fill_raw_vec(RawVec<T>& dst, const std::vector<T>& src) {
    vec_reserve_uninit(dst, src.size());
    for (size_t i = 0; i < src.size(); ++i)
        dst.begin[i] = src[i];
}

// Build a loaded tow/winch chain with N nodes, B coupled dynamic vehicle bodies,
// bilateral chain segments between adjacent nodes, body attachment rows at both ends,
// and unilateral ground/hull contact rows along the chain.
ProblemDesc build_loaded_tow_desc(int32_t N, int32_t B, double mass_scale, double tension_bias) {
    ProblemDesc d{};
    d.num_nodes = N;
    d.num_bodies = B;

    std::vector<double> inv_m(static_cast<size_t>(N));
    for (int32_t i = 0; i < N; ++i)
        inv_m[static_cast<size_t>(i)] = (1.0 / (2.5 + 0.1 * static_cast<double>(i))) * mass_scale;
    fill_raw_vec(d.node_inv_mass, inv_m);

    std::vector<double> binv(static_cast<size_t>(B) * 36u, 0.0);
    for (int32_t b = 0; b < B; ++b) {
        const double inv_mass_b = 1.0 / (800.0 + 250.0 * static_cast<double>(b)) * mass_scale;
        const double inv_iner_b = 1.0 / (1200.0 + 300.0 * static_cast<double>(b)) * mass_scale;
        for (int k = 0; k < 3; ++k)
            binv[static_cast<size_t>(b) * 36u + static_cast<size_t>(k * 6 + k)] = inv_mass_b;
        for (int k = 3; k < 6; ++k)
            binv[static_cast<size_t>(b) * 36u + static_cast<size_t>(k * 6 + k)] = inv_iner_b;
    }
    fill_raw_vec(d.body_inv_inertia_6x6, binv);

    std::vector<int32_t> r_node;
    std::vector<double> r_j0, r_j1, r_comp;
    std::vector<uint8_t> r_uni;
    std::vector<int32_t> r_bptr{0};
    std::vector<int32_t> r_bidx;
    std::vector<double> r_bjac;

    auto add_row = [&](int32_t node, const double j0[3], const double j1[3],
                       double comp, uint8_t uni, int32_t body, const double jb[6]) {
        r_node.push_back(node);
        for (int k = 0; k < 3; ++k) r_j0.push_back(j0[k]);
        for (int k = 0; k < 3; ++k) r_j1.push_back(j1[k]);
        r_comp.push_back(comp);
        r_uni.push_back(uni);
        if (body >= 0 && body < B) {
            r_bidx.push_back(body);
            for (int k = 0; k < 6; ++k) r_bjac.push_back(jb[k]);
        }
        r_bptr.push_back(static_cast<int32_t>(r_bidx.size()));
    };

    const double z3[3] = {0.0, 0.0, 0.0};
    const double z6[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};

    // 1. Bilateral segment stretch rows between node i and i+1 (unilateral=0).
    for (int32_t i = 0; i + 1 < N; ++i) {
        const double j0[3] = {-1.0, -0.05 * tension_bias, 0.0};
        const double j1[3] = {1.0, 0.05 * tension_bias, 0.0};
        add_row(i, j0, j1, 1.0e-4, 0u, -1, z6);
    }

    // 2. Body 0 winch/tow anchor at node 0 (bilateral, 3 axes).
    if (B >= 1) {
        for (int axis = 0; axis < 3; ++axis) {
            double j0[3] = {0.0, 0.0, 0.0};
            double jb[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
            j0[axis] = 1.0;
            jb[axis] = -1.0;
            jb[3 + ((axis + 1) % 3)] = 0.45 * (axis == 0 ? 1.0 : -1.0);
            add_row(0, j0, z3, 5.0e-5, 0u, 0, jb);
        }
    }

    // 3. Body 1 towed vehicle hitch at node N-1 (bilateral, 3 axes).
    if (B >= 2) {
        for (int axis = 0; axis < 3; ++axis) {
            double j0[3] = {0.0, 0.0, 0.0};
            double jb[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
            j0[axis] = 1.0;
            jb[axis] = -1.0;
            jb[3 + ((axis + 2) % 3)] = -0.35;
            add_row(N - 1, j0, z3, 5.0e-5, 0u, 1, jb);
        }
    }

    // 4. Unilateral terrain & vehicle-body contact rows on interior nodes (unilateral=1).
    for (int32_t i = 1; i + 1 < N; ++i) {
        const double j0[3] = {0.0, 1.0, 0.1 * ((i & 1) ? 1.0 : -1.0)};
        const int32_t body = (B >= 2 && i >= N / 2) ? 1 : (B >= 1 ? 0 : -1);
        const double jb[6] = {0.0, -0.5, 0.0, 0.15, 0.0, -0.1};
        add_row(i, j0, z3, 2.0e-4, 1u, body, jb);
    }

    fill_raw_vec(d.row_node, r_node);
    fill_raw_vec(d.row_J0, r_j0);
    fill_raw_vec(d.row_J1, r_j1);
    fill_raw_vec(d.row_compliance, r_comp);
    fill_raw_vec(d.row_is_unilateral, r_uni);
    fill_raw_vec(d.row_body_ptr, r_bptr);
    fill_raw_vec(d.row_body_idx, r_bidx);
    fill_raw_vec(d.row_body_jac, r_bjac);
    return d;
}

// Exact dense scalar reference solving the normal equations for a given active set
// (matches stock StructuredSystem::SolveActiveLinear when disabled).
bool dense_reference_solve(const StructuredSystem& sys,
                           const std::vector<uint8_t>& active,
                           const std::vector<double>& c_eff,
                           std::vector<double>& out_x) {
    const int32_t N = sys.N;
    const int32_t B = sys.desc.num_bodies;
    const int32_t dof_n = sys.dof_n;
    const int32_t dof_b = sys.dof_b;
    const int32_t dim = dof_n + dof_b;

    std::vector<double> A(static_cast<size_t>(dim) * static_cast<size_t>(dim), 0.0);
    std::vector<double> rhs(static_cast<size_t>(dim), 0.0);

    // Node mass diagonal
    for (int32_t i = 0; i < N; ++i) {
        const double m = sys.node_mass.begin[i];
        for (int k = 0; k < 3; ++k)
            A[static_cast<size_t>(i * 3 + k) * dim + static_cast<size_t>(i * 3 + k)] = m;
    }

    // Body inverse-inertia equations in reduced form:
    // stock solves [M_n + J_n^T W J_n, J_n^T W J_b; J_b^T W J_n, I_b^{-1} ...]:
    // Wait: stock uses body_imp = -J_b^T W (J x + c) and x_b = M_b^{-1} body_imp!
    // So the exact augmented system in (x_n, body_imp) is:
    //   x_b = M_b^{-1} * p_b  (where p_b = body_imp)
    //   (M_n + J_n^T W J_n) x_n + (J_n^T W J_b M_b^{-1}) p_b = -J_n^T W c
    //   (J_b^T W J_n) x_n + (I + J_b^T W J_b M_b^{-1}) p_b = -J_b^T W c
    std::vector<double> S_nb(static_cast<size_t>(dof_n) * static_cast<size_t>(dof_b), 0.0);
    std::vector<double> C_bb(static_cast<size_t>(dof_b) * static_cast<size_t>(dof_b), 0.0);
    std::vector<double> rhs_b_imp(static_cast<size_t>(dof_b), 0.0);

    for (int32_t r = 0; r < sys.M; ++r) {
        if (sys.desc.row_is_unilateral.begin[r] != 0u && active[static_cast<size_t>(r)] == 0u)
            continue;
        const double w = sys.row_weight.begin[r];
        const int32_t i = sys.desc.row_node.begin[r];
        const double* j0 = sys.desc.row_J0.begin + static_cast<size_t>(r) * 3;
        const double* j1 = sys.desc.row_J1.begin + static_cast<size_t>(r) * 3;

        auto add_nn = [&](int32_t na, const double* ja, int32_t nb, const double* jb) {
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b)
                    A[static_cast<size_t>(na * 3 + a) * dim + static_cast<size_t>(nb * 3 + b)] += w * ja[a] * jb[b];
        };
        add_nn(i, j0, i, j0);
        if (i + 1 < N) {
            add_nn(i, j0, i + 1, j1);
            add_nn(i + 1, j1, i, j0);
            add_nn(i + 1, j1, i + 1, j1);
        }
        for (int a = 0; a < 3; ++a) {
            rhs[static_cast<size_t>(i * 3 + a)] -= w * j0[a] * c_eff[static_cast<size_t>(r)];
            if (i + 1 < N)
                rhs[static_cast<size_t>((i + 1) * 3 + a)] -= w * j1[a] * c_eff[static_cast<size_t>(r)];
        }

        const int32_t p0 = sys.desc.row_body_ptr.begin[r];
        const int32_t p1 = sys.desc.row_body_ptr.begin[r + 1];
        for (int32_t pu = p0; pu < p1; ++pu) {
            const int32_t bu = sys.desc.row_body_idx.begin[pu] * 6;
            const double* ju = sys.desc.row_body_jac.begin + static_cast<size_t>(pu) * 6;
            for (int a = 0; a < 6; ++a) {
                rhs_b_imp[static_cast<size_t>(bu + a)] -= w * ju[a] * c_eff[static_cast<size_t>(r)];
                for (int k = 0; k < 3; ++k) {
                    S_nb[static_cast<size_t>(i * 3 + k) * dof_b + static_cast<size_t>(bu + a)] += w * j0[k] * ju[a];
                    if (i + 1 < N)
                        S_nb[static_cast<size_t>((i + 1) * 3 + k) * dof_b + static_cast<size_t>(bu + a)] += w * j1[k] * ju[a];
                }
            }
            for (int32_t pv = p0; pv < p1; ++pv) {
                const int32_t bv = sys.desc.row_body_idx.begin[pv] * 6;
                const double* jv = sys.desc.row_body_jac.begin + static_cast<size_t>(pv) * 6;
                for (int a = 0; a < 6; ++a)
                    for (int b = 0; b < 6; ++b)
                        C_bb[static_cast<size_t>(bu + a) * dof_b + static_cast<size_t>(bv + b)] += w * ju[a] * jv[b];
            }
        }
    }

    // Fill body blocks using M_b^{-1} from body_inv_inertia_6x6 (block-diagonal per body).
    auto mul_minv = [&](int32_t row_b, const double* col_vec) {
        const int32_t b = row_b / 6;
        const int32_t lr = row_b % 6;
        const double* M = sys.desc.body_inv_inertia_6x6.begin + static_cast<size_t>(b) * 36u;
        double sum = 0.0;
        for (int k = 0; k < 6; ++k)
            sum += M[lr * 6 + k] * col_vec[b * 6 + k];
        return sum;
    };

    for (int32_t n = 0; n < dof_n; ++n) {
        for (int32_t kb = 0; kb < dof_b; ++kb) {
            // (S_nb * M_b^{-1})[n, kb]
            const int32_t b = kb / 6;
            const int32_t kc = kb % 6;
            const double* M = sys.desc.body_inv_inertia_6x6.begin + static_cast<size_t>(b) * 36u;
            double v = 0.0;
            for (int r = 0; r < 6; ++r)
                v += S_nb[static_cast<size_t>(n) * dof_b + static_cast<size_t>(b * 6 + r)] * M[r * 6 + kc];
            A[static_cast<size_t>(n) * dim + static_cast<size_t>(dof_n + kb)] = v;
            A[static_cast<size_t>(dof_n + kb) * dim + static_cast<size_t>(n)] =
                S_nb[static_cast<size_t>(n) * dof_b + static_cast<size_t>(kb)];
        }
    }
    for (int32_t rb = 0; rb < dof_b; ++rb) {
        rhs[static_cast<size_t>(dof_n + rb)] = rhs_b_imp[static_cast<size_t>(rb)];
        for (int32_t cb = 0; cb < dof_b; ++cb) {
            const int32_t b = cb / 6;
            const int32_t kc = cb % 6;
            const double* M = sys.desc.body_inv_inertia_6x6.begin + static_cast<size_t>(b) * 36u;
            double v = (rb == cb) ? 1.0 : 0.0;
            for (int r = 0; r < 6; ++r)
                v += C_bb[static_cast<size_t>(rb) * dof_b + static_cast<size_t>(b * 6 + r)] * M[r * 6 + kc];
            A[static_cast<size_t>(dof_n + rb) * dim + static_cast<size_t>(dof_n + cb)] = v;
        }
    }

    // Partial-pivoted Gaussian elimination on A * [x_n; p_b] = rhs.
    for (int32_t col = 0; col < dim; ++col) {
        int32_t piv = col;
        double best = std::fabs(A[static_cast<size_t>(col) * dim + col]);
        for (int32_t r = col + 1; r < dim; ++r) {
            const double a = std::fabs(A[static_cast<size_t>(r) * dim + col]);
            if (a > best) {
                best = a;
                piv = r;
            }
        }
        if (!(best > 1.0e-18)) return false;
        if (piv != col) {
            for (int32_t c = col; c < dim; ++c)
                std::swap(A[static_cast<size_t>(col) * dim + c], A[static_cast<size_t>(piv) * dim + c]);
            std::swap(rhs[static_cast<size_t>(col)], rhs[static_cast<size_t>(piv)]);
        }
        const double inv_p = 1.0 / A[static_cast<size_t>(col) * dim + col];
        for (int32_t r = col + 1; r < dim; ++r) {
            const double f = A[static_cast<size_t>(r) * dim + col] * inv_p;
            if (f == 0.0) continue;
            for (int32_t c = col; c < dim; ++c)
                A[static_cast<size_t>(r) * dim + c] -= f * A[static_cast<size_t>(col) * dim + c];
            rhs[static_cast<size_t>(r)] -= f * rhs[static_cast<size_t>(col)];
        }
    }
    std::vector<double> sol(static_cast<size_t>(dim), 0.0);
    for (int32_t r = dim - 1; r >= 0; --r) {
        double s = rhs[static_cast<size_t>(r)];
        for (int32_t c = r + 1; c < dim; ++c)
            s -= A[static_cast<size_t>(r) * dim + c] * sol[static_cast<size_t>(c)];
        sol[static_cast<size_t>(r)] = s / A[static_cast<size_t>(r) * dim + r];
    }

    out_x.resize(static_cast<size_t>(dim));
    for (int32_t i = 0; i < dof_n; ++i)
        out_x[static_cast<size_t>(i)] = sol[static_cast<size_t>(i)];
    for (int32_t i = 0; i < dof_b; ++i)
        out_x[static_cast<size_t>(dof_n + i)] = mul_minv(i, sol.data() + dof_n);
    (void)B;
    return true;
}

void test_loaded_multichain_gen1_parity_and_schur_epoch_reset() {
    const size_t alloc_before = g_alloc_count;
    const size_t free_before = g_free_count;

    // Reset runtime state and seed initial world epoch.
    std::memset(&g_chain_state, 0, sizeof(g_chain_state));
    g_chain_state.cache_epoch = 1u;

    StructuredSystem chains[2]{};
    // Chain 0: B=1 single vehicle winch (N=16); Chain 1: B=2 two-vehicle heavy tow (N=24).
    const int32_t Ns[2] = {16, 24};
    const int32_t Bs[2] = {1, 2};

    for (int c = 0; c < 2; ++c) {
        ProblemDesc desc = build_loaded_tow_desc(Ns[c], Bs[c], 1.0, 1.0);
        dt_chain_build_base(&chains[c], &desc);
        destroy_problem_desc(desc);
        assert(chains[c].has_bad_compliance == 0u);

        const int32_t M = chains[c].M;
        std::vector<double> c_eff_v(static_cast<size_t>(M), 0.0);
        for (int32_t r = 0; r < M; ++r) {
            // Mix of pulling stretch + penetrating unilateral contacts (negative c_eff).
            c_eff_v[static_cast<size_t>(r)] = (chains[c].desc.row_is_unilateral.begin[r] != 0u)
                ? ((r % 2 == 0) ? -0.35 : 0.25)
                : ((r % 3 == 0) ? 0.15 : -0.10);
        }
        RawVec<double> rv_c{c_eff_v.data(), c_eff_v.data() + M, c_eff_v.data() + M};
        RawVec<double> x_io{}, body_imp{}, lambda_out{};
        RawVec<uint8_t> inactive_io{};
        ActiveSetResult res{};

        // Solve active set on loaded chain and verify KKT optimality + parity against dense scalar oracle!
        dt_chain_solve_active_set(&res, &chains[c], &rv_c, &x_io, &body_imp, &inactive_io, &lambda_out, 1.0e-7, 32);
        assert(res.converged == 1u && res.failed == 0u);

        std::vector<uint8_t> act_set(static_cast<size_t>(M), 0u);
        for (int32_t r = 0; r < M; ++r)
            act_set[static_cast<size_t>(r)] = (inactive_io.begin[r] == 0u) ? 1u : 0u;

        std::vector<double> ref_x;
        assert(dense_reference_solve(chains[c], act_set, c_eff_v, ref_x));
        assert(x_io.size() == ref_x.size());
        for (size_t k = 0; k < ref_x.size(); ++k) {
            const double diff = std::fabs(x_io.begin[k] - ref_x[k]);
            assert(std::isfinite(x_io.begin[k]));
            assert(diff <= 1.0e-8 * std::max(1.0, std::fabs(ref_x[k])));
        }

        // Verify KKT complementarity for all unilateral rows: inactive -> g >= -tol, active -> lambda >= 0 & g <= tol.
        RawVec<double> g_chk{};
        dt_chain_eval_residuals(&chains[c], &x_io, &rv_c, &g_chk);
        for (int32_t r = 0; r < M; ++r) {
            if (chains[c].desc.row_is_unilateral.begin[r] != 0u) {
                if (inactive_io.begin[r] != 0u) {
                    assert(g_chk.begin[r] >= -1.0e-5 && lambda_out.begin[r] == 0.0);
                } else {
                    assert(g_chk.begin[r] <= 1.0e-5 && lambda_out.begin[r] >= -1.0e-7);
                }
            }
        }

        // Now test co-op ownership handoff (shown-to-solved shock -> taut -> solved-to-shown release):
        // Warm-starting from previous inactive_io across a sudden tension & contact flip must converge identically!
        for (int32_t r = 0; r < M; ++r) {
            c_eff_v[static_cast<size_t>(r)] = (chains[c].desc.row_is_unilateral.begin[r] != 0u)
                ? ((r % 2 == 1) ? -0.80 : 0.50)
                : 0.45;
        }
        dt_chain_solve_active_set(&res, &chains[c], &rv_c, &x_io, &body_imp, &inactive_io, &lambda_out, 1.0e-7, 32);
        assert(res.converged == 1u && res.failed == 0u);
        for (int32_t r = 0; r < M; ++r)
            act_set[static_cast<size_t>(r)] = (inactive_io.begin[r] == 0u) ? 1u : 0u;
        assert(dense_reference_solve(chains[c], act_set, c_eff_v, ref_x));
        for (size_t k = 0; k < ref_x.size(); ++k) {
            assert(std::fabs(x_io.begin[k] - ref_x[k]) <= 1.0e-8 * std::max(1.0, std::fabs(ref_x[k])));
        }

        free_vec(x_io);
        free_vec(body_imp);
        free_vec(lambda_out);
        free_vec(inactive_io);
        free_vec(g_chk);
    }

    // Critical regression: Save/reload cache_epoch invalidation of SchurCacheSlot for B=2 chain!
    // 1. Prime SchurCacheSlot for chains[1] at epoch E, then do a partial start_node > 0 refactor to prove chunk reuse.
    StructuredSystem& c2 = chains[1];
    std::vector<uint8_t> act(static_cast<size_t>(c2.M), 1u);
    RawVec<uint8_t> rv_act{act.data(), act.data() + act.size(), act.data() + act.size()};
    assert(dt_chain_factor_active(&c2, &rv_act, 0) == 1u);
    const uint64_t reused_before = g_chain_state.schur_chunks_reused;
    assert(dt_chain_factor_active(&c2, &rv_act, 16) == 1u);
    assert(g_chain_state.schur_chunks_reused > reused_before); // Confirmed Schur chunks were cached & reused!

    // 2. Simulate world/save reload bumping cache_epoch while reusing the SAME StructuredSystem* address!
    alignas(16) uint8_t dummy_line[0xC00]{};
    int world_reloaded = 999;
    dt_chain_build_and_solve_gate(&world_reloaded, dummy_line);
    const uint64_t reused_at_reload = g_chain_state.schur_chunks_reused;
    const uint64_t computed_at_reload = g_chain_state.schur_chunks_computed;

    // Even with start_node == 16 (partial refactor request), bumped cache_epoch MUST invalidate
    // stale SchurCacheSlot chunks and recompute ALL chunks cleanly!
    assert(dt_chain_factor_active(&c2, &rv_act, 16) == 1u);
    assert(g_chain_state.schur_chunks_reused == reused_at_reload);
    assert(g_chain_state.schur_chunks_computed > computed_at_reload);

    // Verify linear solve matches dense scalar reference after reload!
    std::vector<double> c_eff_reload(static_cast<size_t>(c2.M), -0.25);
    RawVec<double> rv_cr{c_eff_reload.data(), c_eff_reload.data() + c2.M, c_eff_reload.data() + c2.M};
    RawVec<double> x_out{}, b_imp{};
    int32_t refactors = 0;
    assert(dt_chain_solve_active_linear(&c2, &rv_act, &rv_cr, &x_out, &b_imp, &refactors) == 1u);
    std::vector<double> ref_reload;
    assert(dense_reference_solve(c2, act, c_eff_reload, ref_reload));
    for (size_t k = 0; k < ref_reload.size(); ++k) {
        assert(std::fabs(x_out.begin[k] - ref_reload[k]) <= 1.0e-8 * std::max(1.0, std::fabs(ref_reload[k])));
    }
    free_vec(x_out);
    free_vec(b_imp);

    destroy_structured_system(chains[0]);
    destroy_structured_system(chains[1]);
    assert(g_alloc_count - alloc_before == g_free_count - free_before);
    std::printf("[PASS] test_loaded_multichain_gen1_parity_and_schur_epoch_reset\n");
}

}  // namespace

int main() {
    test_loaded_multichain_gen1_parity_and_schur_epoch_reset();
    std::printf("ALL tow_load_and_handoff ASan+UBSan tests PASSED.\n");
    return 0;
}
