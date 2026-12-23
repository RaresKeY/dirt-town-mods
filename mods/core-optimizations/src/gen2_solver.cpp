// Dirt Town Tow-Chain Optimization — Gen-2 Solver Backend (Staging Build 27267753+)
//
// Pure-math AVX2+FMA acceleration layered cleanly on top of the remade unified tow+winch
// 4x4 block-tridiagonal solver and NodeContact sort:
//   1. 4x4 block-tridiagonal Schur-complement factorization (in-register 8-YMM Gauss-Jordan
//      with partial pivoting, decoupled 3x3+1 fast path, and zero-off-diagonal slack skip).
//   2. 4x4 block-tridiagonal forward/backward substitution (4-wide AVX2+FMA with sparse-RHS
//      and zero-tail skips for Schur-complement column solves).
//   3. Zero-allocation AVX2 cycle-permuted stable sort for 256-byte NodeContact records
//      (ascending by double gap at +0x08), bypassing per-tick temporary buffer heap allocation.

#include "chain_types.h"

#include <immintrin.h>

extern "C" {
extern void* dt_ptr_dt_gen2_stock_aligned_delete;
extern uint8_t dt_gen2_vec_size_abi;
}

namespace dt_chain {

// Stock std::vector<Mat4d> / std::vector<Vec4d> use unaligned operator new (16-byte aligned
// on Win64), so these structs MUST keep natural 8-byte alignment and use unaligned AVX2 loads/stores.
struct Mat4d {
    double m[16];
};
static_assert(sizeof(Mat4d) == 128);

struct Vec4d {
    double v[4];
};
static_assert(sizeof(Vec4d) == 32);

struct Gen2TempBuf {
    int64_t orig_len;
    int64_t len;
    void* buf;
};
static_assert(sizeof(Gen2TempBuf) == 24);

struct Gen2NodeContactRaw {
    int32_t node_idx;
    int32_t pad0;
    double gap;
    uint8_t rest[0xF0];
};
static_assert(sizeof(Gen2NodeContactRaw) == 0x100);
static_assert(offsetof(Gen2NodeContactRaw, gap) == 0x08);

namespace {

using AlignedDeleteFn = DT_MS_ABI void (*)(void*, size_t, size_t);

inline double fabs_d(double x) noexcept {
    return _mm_cvtsd_f64(_mm_andnot_pd(_mm_set_sd(-0.0), _mm_set_sd(x)));
}

template <int Col>
inline double lane_get(__m256d v) noexcept {
    if constexpr (Col == 0) {
        return _mm256_cvtsd_f64(v);
    } else if constexpr (Col == 1) {
        const __m128d lo = _mm256_castpd256_pd128(v);
        return _mm_cvtsd_f64(_mm_unpackhi_pd(lo, lo));
    } else if constexpr (Col == 2) {
        return _mm_cvtsd_f64(_mm256_extractf128_pd(v, 1));
    } else {
        const __m128d hi = _mm256_extractf128_pd(v, 1);
        return _mm_cvtsd_f64(_mm_unpackhi_pd(hi, hi));
    }
}

template <int Col>
inline __m256d lane_bcast(__m256d v) noexcept {
    if constexpr (Col == 0) {
        return _mm256_permute4x64_pd(v, 0x00);
    } else if constexpr (Col == 1) {
        return _mm256_permute4x64_pd(v, 0x55);
    } else if constexpr (Col == 2) {
        return _mm256_permute4x64_pd(v, 0xAA);
    } else {
        return _mm256_permute4x64_pd(v, 0xFF);
    }
}

// True iff every lane is exact +0.0 or -0.0 (false for any non-zero finite, Inf, or NaN).
inline bool is_zero_vec4(__m256d v) noexcept {
    const __m256d nz = _mm256_cmp_pd(v, _mm256_setzero_pd(), _CMP_NEQ_UQ);
    return _mm256_movemask_pd(nz) == 0;
}

inline bool is_zero_mat4(const __m256d r[4]) noexcept {
    const __m256d z = _mm256_setzero_pd();
    const __m256d m01 = _mm256_or_pd(_mm256_cmp_pd(r[0], z, _CMP_NEQ_UQ),
                                     _mm256_cmp_pd(r[1], z, _CMP_NEQ_UQ));
    const __m256d m23 = _mm256_or_pd(_mm256_cmp_pd(r[2], z, _CMP_NEQ_UQ),
                                     _mm256_cmp_pd(r[3], z, _CMP_NEQ_UQ));
    return _mm256_movemask_pd(_mm256_or_pd(m01, m23)) == 0;
}

// True iff every entry of the 4x4 matrix is finite (neither Inf nor NaN).
inline bool is_finite_mat4(const __m256d r[4]) noexcept {
    const __m256d z = _mm256_setzero_pd();
    const __m256d b0 = _mm256_cmp_pd(_mm256_sub_pd(r[0], r[0]), z, _CMP_NEQ_UQ);
    const __m256d b1 = _mm256_cmp_pd(_mm256_sub_pd(r[1], r[1]), z, _CMP_NEQ_UQ);
    const __m256d b2 = _mm256_cmp_pd(_mm256_sub_pd(r[2], r[2]), z, _CMP_NEQ_UQ);
    const __m256d b3 = _mm256_cmp_pd(_mm256_sub_pd(r[3], r[3]), z, _CMP_NEQ_UQ);
    return _mm256_movemask_pd(_mm256_or_pd(_mm256_or_pd(b0, b1), _mm256_or_pd(b2, b3))) == 0;
}

inline void load_mat4(const Mat4d& src, __m256d r[4]) noexcept {
    r[0] = _mm256_loadu_pd(src.m + 0);
    r[1] = _mm256_loadu_pd(src.m + 4);
    r[2] = _mm256_loadu_pd(src.m + 8);
    r[3] = _mm256_loadu_pd(src.m + 12);
}

inline void store_mat4(Mat4d& dst, const __m256d r[4]) noexcept {
    _mm256_storeu_pd(dst.m + 0, r[0]);
    _mm256_storeu_pd(dst.m + 4, r[1]);
    _mm256_storeu_pd(dst.m + 8, r[2]);
    _mm256_storeu_pd(dst.m + 12, r[3]);
}

inline void zero_mat4(Mat4d& dst) noexcept {
    const __m256d z = _mm256_setzero_pd();
    _mm256_storeu_pd(dst.m + 0, z);
    _mm256_storeu_pd(dst.m + 4, z);
    _mm256_storeu_pd(dst.m + 8, z);
    _mm256_storeu_pd(dst.m + 12, z);
}

// Row-major 4x4 matrix * 4-vector using 1-uop AVX2 unpack/permute reduction (avoids vhaddpd).
inline __m256d mat4_mul_vec4(const Mat4d& a, __m256d v) noexcept {
    const __m256d p0 = _mm256_mul_pd(_mm256_loadu_pd(a.m + 0), v);
    const __m256d p1 = _mm256_mul_pd(_mm256_loadu_pd(a.m + 4), v);
    const __m256d p2 = _mm256_mul_pd(_mm256_loadu_pd(a.m + 8), v);
    const __m256d p3 = _mm256_mul_pd(_mm256_loadu_pd(a.m + 12), v);
    const __m256d s01 = _mm256_add_pd(_mm256_unpacklo_pd(p0, p1), _mm256_unpackhi_pd(p0, p1));
    const __m256d s23 = _mm256_add_pd(_mm256_unpacklo_pd(p2, p3), _mm256_unpackhi_pd(p2, p3));
    const __m256d lo = _mm256_permute2f128_pd(s01, s23, 0x20);
    const __m256d hi = _mm256_permute2f128_pd(s01, s23, 0x31);
    return _mm256_add_pd(lo, hi);
}

// Zero-fill `bytes` (multiple of 32) using AVX2 stores.
inline void zero_bytes_32(void* dst, size_t bytes) noexcept {
    auto* p = static_cast<uint8_t*>(dst);
    const __m256i z = _mm256_setzero_si256();
    size_t i = 0;
    for (; i + 32 <= bytes; i += 32) {
        _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(p + i), z);
    }
    for (; i < bytes; ++i) {
        p[i] = 0;
    }
}

// Match libstdc++ std::vector<T>::resize(n) semantics using the game's operator new/delete.
// Engine vectors switched from {begin, end, cap} to {data, size, cap} on build 27601761.
template <typename T>
inline size_t gen2_vec_size(const RawVec<T>& v) noexcept {
    if (dt_gen2_vec_size_abi != 0u) {
        return static_cast<size_t>(reinterpret_cast<uintptr_t>(v.end));
    }
    return v.size();
}

template <typename T>
inline size_t gen2_vec_capacity(const RawVec<T>& v) noexcept {
    if (dt_gen2_vec_size_abi != 0u) {
        return static_cast<size_t>(reinterpret_cast<uintptr_t>(v.cap));
    }
    return v.capacity();
}

template <typename T>
inline void gen2_vec_set_size(RawVec<T>& v, size_t n) noexcept {
    if (dt_gen2_vec_size_abi != 0u) {
        v.end = reinterpret_cast<T*>(static_cast<uintptr_t>(n));
    } else {
        v.end = v.begin + n;
    }
}

template <typename T>
inline void gen2_vec_set_cap(RawVec<T>& v, size_t cap) noexcept {
    if (dt_gen2_vec_size_abi != 0u) {
        v.cap = reinterpret_cast<T*>(static_cast<uintptr_t>(cap));
    } else {
        v.cap = v.begin + cap;
    }
}

template <typename T>
inline void vec_resize_zero_preserve(RawVec<T>& v, size_t n) noexcept {
    const size_t cur_sz = gen2_vec_size(v);
    if (n == cur_sz) {
        return;
    }
    if (n < cur_sz) {
        gen2_vec_set_size(v, n);
        return;
    }
    const size_t cur_cap = gen2_vec_capacity(v);
    if (n <= cur_cap) {
        zero_bytes_32(v.begin + cur_sz, (n - cur_sz) * sizeof(T));
        gen2_vec_set_size(v, n);
        return;
    }
    const size_t delta = n - cur_sz;
    const size_t add = (cur_sz >= delta) ? cur_sz : delta;
    const size_t new_cap = cur_sz + add;
    auto* mem = static_cast<T*>(dt_chain_alloc(new_cap * sizeof(T)));
    if (cur_sz > 0) {
        copy_bytes(mem, v.begin, cur_sz * sizeof(T));
    }
    zero_bytes_32(mem + cur_sz, delta * sizeof(T));
    if (v.begin != nullptr) {
        dt_chain_free(v.begin, cur_cap * sizeof(T));
    }
    v.begin = mem;
    gen2_vec_set_size(v, n);
    gen2_vec_set_cap(v, new_cap);
}

template <int Col, int Dim>
inline bool gj_eliminate_col(__m256d s[4], __m256d inv[4]) noexcept {
    int piv_row = Col;
    double best_abs = fabs_d(lane_get<Col>(s[Col]));
    if constexpr (Col + 1 < Dim) {
        const double a1 = fabs_d(lane_get<Col>(s[Col + 1]));
        if (a1 > best_abs) {
            best_abs = a1;
            piv_row = Col + 1;
        }
    }
    if constexpr (Col + 2 < Dim) {
        const double a2 = fabs_d(lane_get<Col>(s[Col + 2]));
        if (a2 > best_abs) {
            best_abs = a2;
            piv_row = Col + 2;
        }
    }
    if constexpr (Col + 3 < Dim) {
        const double a3 = fabs_d(lane_get<Col>(s[Col + 3]));
        if (a3 > best_abs) {
            best_abs = a3;
            piv_row = Col + 3;
        }
    }
    // Rejects <= 1e-300 AND NaN identically to stock's `vcomisd + ja`.
    if (!(best_abs > 1.0e-300)) {
        return false;
    }

    if (piv_row != Col) {
        const __m256d ts = s[Col];
        s[Col] = s[piv_row];
        s[piv_row] = ts;
        const __m256d ti = inv[Col];
        inv[Col] = inv[piv_row];
        inv[piv_row] = ti;
    }

    const double piv = lane_get<Col>(s[Col]);
    const __m256d vinv = _mm256_set1_pd(1.0 / piv);
    s[Col] = _mm256_mul_pd(s[Col], vinv);
    inv[Col] = _mm256_mul_pd(inv[Col], vinv);

    auto elim_row = [&](int r) noexcept {
        const double fs = lane_get<Col>(s[r]);
        if (fs != 0.0) {
            const __m256d vf = _mm256_set1_pd(fs);
            s[r] = _mm256_fnmadd_pd(vf, s[Col], s[r]);
            inv[r] = _mm256_fnmadd_pd(vf, inv[Col], inv[r]);
        }
    };
    if constexpr (Col != 0) elim_row(0);
    if constexpr (Col != 1 && Dim > 1) elim_row(1);
    if constexpr (Col != 2 && Dim > 2) elim_row(2);
    if constexpr (Col != 3 && Dim > 3) elim_row(3);
    return true;
}

// In-register 4x4 Gauss-Jordan inversion with partial pivoting.
// Decoupled 3x3+1 blocks (slack edges with diag[3][3] = -1 and zero row/col 3 coupling)
// take the bit-equivalent 3x3+1 fast path without touching row/col 3.
inline bool invert_4x4_avx2(__m256d s[4], __m256d inv[4]) noexcept {
    inv[0] = _mm256_set_pd(0.0, 0.0, 0.0, 1.0);
    inv[1] = _mm256_set_pd(0.0, 0.0, 1.0, 0.0);
    inv[2] = _mm256_set_pd(0.0, 1.0, 0.0, 0.0);
    inv[3] = _mm256_set_pd(1.0, 0.0, 0.0, 0.0);

    const double s03 = lane_get<3>(s[0]);
    const double s13 = lane_get<3>(s[1]);
    const double s23 = lane_get<3>(s[2]);
    const double s30 = lane_get<0>(s[3]);
    const double s31 = lane_get<1>(s[3]);
    const double s32 = lane_get<2>(s[3]);
    if (s03 == 0.0 && s13 == 0.0 && s23 == 0.0 &&
        s30 == 0.0 && s31 == 0.0 && s32 == 0.0) {
        if (!gj_eliminate_col<0, 3>(s, inv)) return false;
        if (!gj_eliminate_col<1, 3>(s, inv)) return false;
        if (!gj_eliminate_col<2, 3>(s, inv)) return false;
        const double d33 = lane_get<3>(s[3]);
        if (!(fabs_d(d33) > 1.0e-300)) {
            return false;
        }
        inv[3] = _mm256_set_pd(1.0 / d33, 0.0, 0.0, 0.0);
        return true;
    }

    if (!gj_eliminate_col<0, 4>(s, inv)) return false;
    if (!gj_eliminate_col<1, 4>(s, inv)) return false;
    if (!gj_eliminate_col<2, 4>(s, inv)) return false;
    if (!gj_eliminate_col<3, 4>(s, inv)) return false;
    return true;
}

// 256-byte (8 x YMM) unaligned copy for Gen-2 NodeContact elements.
inline void copy_contact_256(Gen2NodeContactRaw* dst, const Gen2NodeContactRaw* src) noexcept {
    const auto* s = reinterpret_cast<const uint8_t*>(src);
    auto* d = reinterpret_cast<uint8_t*>(dst);
    const __m256i v0 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0x00));
    const __m256i v1 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0x20));
    const __m256i v2 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0x40));
    const __m256i v3 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0x60));
    const __m256i v4 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0x80));
    const __m256i v5 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0xA0));
    const __m256i v6 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0xC0));
    const __m256i v7 = _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(s + 0xE0));
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0x00), v0);
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0x20), v1);
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0x40), v2);
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0x60), v3);
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0x80), v4);
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0xA0), v5);
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0xC0), v6);
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(d + 0xE0), v7);
}

inline void swap_contact_256(Gen2NodeContactRaw* a, Gen2NodeContactRaw* b) noexcept {
    if (a == b) return;
    Gen2NodeContactRaw tmp;
    copy_contact_256(&tmp, a);
    copy_contact_256(a, b);
    copy_contact_256(b, &tmp);
}

inline void insertion_sort_256(Gen2NodeContactRaw* begin, size_t n) noexcept {
    Gen2NodeContactRaw key_item;
    for (size_t i = 1; i < n; ++i) {
        const double g = begin[i].gap;
        if (!(g < begin[i - 1].gap)) {
            continue;
        }
        copy_contact_256(&key_item, &begin[i]);
        size_t j = i;
        do {
            copy_contact_256(&begin[j], &begin[j - 1]);
            --j;
        } while (j > 0 && g < begin[j - 1].gap);
        copy_contact_256(&begin[j], &key_item);
    }
}

inline void reverse_range_256(Gen2NodeContactRaw* a, size_t count) noexcept {
    size_t lo = 0;
    size_t hi = count;
    while (lo + 1 < hi) {
        --hi;
        swap_contact_256(&a[lo], &a[hi]);
        ++lo;
    }
}

inline void rotate_256(Gen2NodeContactRaw* first, size_t mid, size_t last) noexcept {
    if (mid == 0 || mid == last) return;
    reverse_range_256(first, mid);
    reverse_range_256(first + mid, last - mid);
    reverse_range_256(first, last);
}

inline size_t lower_bound_gap(const Gen2NodeContactRaw* a, size_t count, double val) noexcept {
    size_t lo = 0;
    size_t len = count;
    while (len > 0) {
        const size_t half = len >> 1;
        const size_t mid = lo + half;
        if (a[mid].gap < val) {
            lo = mid + 1;
            len -= half + 1;
        } else {
            len = half;
        }
    }
    return lo;
}

inline size_t upper_bound_gap(const Gen2NodeContactRaw* a, size_t count, double val) noexcept {
    size_t lo = 0;
    size_t len = count;
    while (len > 0) {
        const size_t half = len >> 1;
        const size_t mid = lo + half;
        if (val < a[mid].gap) {
            len = half;
        } else {
            lo = mid + 1;
            len -= half + 1;
        }
    }
    return lo;
}

// Zero-allocation in-place stable merge (used only when n > kIdxSortMax).
void merge_without_buffer_256(Gen2NodeContactRaw* first, size_t len1, size_t len2) noexcept {
    if (len1 == 0 || len2 == 0) return;
    if (len1 + len2 == 2) {
        if (first[1].gap < first[0].gap) {
            swap_contact_256(&first[0], &first[1]);
        }
        return;
    }
    size_t cut1 = 0;
    size_t cut2 = 0;
    if (len1 > len2) {
        cut1 = len1 >> 1;
        cut2 = lower_bound_gap(first + len1, len2, first[cut1].gap);
    } else {
        cut2 = len2 >> 1;
        cut1 = upper_bound_gap(first, len1, first[len1 + cut2].gap);
    }
    rotate_256(first + cut1, len1 - cut1, (len1 - cut1) + cut2);
    const size_t new_mid = cut1 + cut2;
    merge_without_buffer_256(first, cut1, cut2);
    merge_without_buffer_256(first + new_mid, len1 - cut1, len2 - cut2);
}

void inplace_stable_sort_256(Gen2NodeContactRaw* first, size_t n) noexcept {
    if (n <= 24) {
        insertion_sort_256(first, n);
        return;
    }
    const size_t half = n >> 1;
    inplace_stable_sort_256(first, half);
    inplace_stable_sort_256(first + half, n - half);
    if (!(first[half].gap < first[half - 1].gap)) {
        return;
    }
    merge_without_buffer_256(first, half, n - half);
}

// Outlined cycle-permuted stable sort for medium arrays (25 <= n <= 512) so small arrays
// never touch the ~9 KiB stack frame.
struct Gen2SortKeyIdx {
    double gap;
    uint32_t orig_idx;
    uint32_t pad;
};

__attribute__((noinline))
void sort_contacts_indexed_256(Gen2NodeContactRaw* begin, size_t n) noexcept {
    constexpr size_t kIdxMax = 512;
    Gen2SortKeyIdx keys[kIdxMax];
    for (size_t i = 0; i < n; ++i) {
        keys[i].gap = begin[i].gap;
        keys[i].orig_idx = static_cast<uint32_t>(i);
        keys[i].pad = 0;
    }

    auto key_greater = [](const Gen2SortKeyIdx& a, const Gen2SortKeyIdx& b) noexcept -> bool {
        if (b.gap < a.gap) return true;
        if (a.gap < b.gap) return false;
        return a.orig_idx > b.orig_idx;
    };

    auto sift_down = [&](size_t start, size_t count) noexcept {
        size_t root = start;
        while (root * 2 + 1 < count) {
            const size_t child = root * 2 + 1;
            size_t swap_idx = root;
            if (key_greater(keys[child], keys[swap_idx])) {
                swap_idx = child;
            }
            if (child + 1 < count && key_greater(keys[child + 1], keys[swap_idx])) {
                swap_idx = child + 1;
            }
            if (swap_idx == root) {
                return;
            }
            const Gen2SortKeyIdx t = keys[root];
            keys[root] = keys[swap_idx];
            keys[swap_idx] = t;
            root = swap_idx;
        }
    };

    for (size_t start = n / 2; start > 0; --start) {
        sift_down(start - 1, n);
    }
    for (size_t end = n; end > 1; --end) {
        const Gen2SortKeyIdx t = keys[0];
        keys[0] = keys[end - 1];
        keys[end - 1] = t;
        sift_down(0, end - 1);
    }

    uint8_t done[kIdxMax];
    for (size_t i = 0; i < n; ++i) {
        done[i] = 0;
    }
    Gen2NodeContactRaw tmp;
    for (size_t i = 0; i < n; ++i) {
        if (done[i] != 0 || keys[i].orig_idx == i) {
            done[i] = 1;
            continue;
        }
        copy_contact_256(&tmp, &begin[i]);
        size_t hole = i;
        while (true) {
            done[hole] = 1;
            const size_t src = keys[hole].orig_idx;
            if (src == i) {
                copy_contact_256(&begin[hole], &tmp);
                break;
            }
            copy_contact_256(&begin[hole], &begin[src]);
            hole = src;
        }
    }
}

}  // namespace

extern "C" {

// AVX2+FMA replacement for Gen-2 4x4 block-tridiagonal Schur factorization.
// Factors symmetric block-tridiagonal A with diagonal blocks diag[0..N-1],
// superdiagonal blocks upper[0..N-2], and subdiagonal blocks L_{i+1} = upper[i]^T.
// Outputs out_inv_diag[i] = S_i^{-1} and out_upper_mult[i] = S_i^{-1} * upper[i].
DT_MS_ABI uint8_t dt_gen2_block4_factor(const RawVec<Mat4d>* diag,
                                        const RawVec<Mat4d>* upper,
                                        RawVec<Mat4d>* out_inv_diag,
                                        RawVec<Mat4d>* out_upper_mult) {
    const size_t n = gen2_vec_size(*diag);
    vec_resize_zero_preserve(*out_inv_diag, n);
    vec_resize_zero_preserve(*out_upper_mult, n);
    if (n == 0) {
        return 1u;
    }

    const Mat4d* d_ptr = diag->begin;
    const Mat4d* u_ptr = upper->begin;
    Mat4d* inv_ptr = out_inv_diag->begin;
    Mat4d* mult_ptr = out_upper_mult->begin;

    __m256d s[4];
    load_mat4(d_ptr[0], s);

    for (size_t i = 0; i < n; ++i) {
        __m256d inv[4];
        if (!invert_4x4_avx2(s, inv)) {
            return 0u;
        }
        store_mat4(inv_ptr[i], inv);

        if (i + 1 == n) {
            return 1u;
        }

        __m256d u[4];
        load_mat4(u_ptr[i], u);

        if (is_zero_mat4(u) && is_finite_mat4(inv)) {
            zero_mat4(mult_ptr[i]);
            load_mat4(d_ptr[i + 1], s);
            continue;
        }

        // M_i = inv_diag[i] * U_i (row-vector broadcast-FMA, zero horizontal adds).
        __m256d m[4];
        for (int r = 0; r < 4; ++r) {
            __m256d acc = _mm256_mul_pd(lane_bcast<0>(inv[r]), u[0]);
            acc = _mm256_fmadd_pd(lane_bcast<1>(inv[r]), u[1], acc);
            acc = _mm256_fmadd_pd(lane_bcast<2>(inv[r]), u[2], acc);
            acc = _mm256_fmadd_pd(lane_bcast<3>(inv[r]), u[3], acc);
            m[r] = acc;
        }
        store_mat4(mult_ptr[i], m);

        // Next Schur complement: S_{i+1} = diag[i+1] - U_i^T * M_i.
        load_mat4(d_ptr[i + 1], s);
        s[0] = _mm256_fnmadd_pd(lane_bcast<0>(u[0]), m[0], s[0]);
        s[0] = _mm256_fnmadd_pd(lane_bcast<0>(u[1]), m[1], s[0]);
        s[0] = _mm256_fnmadd_pd(lane_bcast<0>(u[2]), m[2], s[0]);
        s[0] = _mm256_fnmadd_pd(lane_bcast<0>(u[3]), m[3], s[0]);

        s[1] = _mm256_fnmadd_pd(lane_bcast<1>(u[0]), m[0], s[1]);
        s[1] = _mm256_fnmadd_pd(lane_bcast<1>(u[1]), m[1], s[1]);
        s[1] = _mm256_fnmadd_pd(lane_bcast<1>(u[2]), m[2], s[1]);
        s[1] = _mm256_fnmadd_pd(lane_bcast<1>(u[3]), m[3], s[1]);

        s[2] = _mm256_fnmadd_pd(lane_bcast<2>(u[0]), m[0], s[2]);
        s[2] = _mm256_fnmadd_pd(lane_bcast<2>(u[1]), m[1], s[2]);
        s[2] = _mm256_fnmadd_pd(lane_bcast<2>(u[2]), m[2], s[2]);
        s[2] = _mm256_fnmadd_pd(lane_bcast<2>(u[3]), m[3], s[2]);

        s[3] = _mm256_fnmadd_pd(lane_bcast<3>(u[0]), m[0], s[3]);
        s[3] = _mm256_fnmadd_pd(lane_bcast<3>(u[1]), m[1], s[3]);
        s[3] = _mm256_fnmadd_pd(lane_bcast<3>(u[2]), m[2], s[3]);
        s[3] = _mm256_fnmadd_pd(lane_bcast<3>(u[3]), m[3], s[3]);
    }
    return 1u;
}

// AVX2+FMA replacement for Gen-2 4x4 block-tridiagonal forward/backward solve.
// Solves A * x = rhs using precomputed inv_diag[0..N-1], upper_mult[0..N-2], upper[0..N-2].
DT_MS_ABI void dt_gen2_block4_solve(const RawVec<Mat4d>* inv_diag,
                                    const RawVec<Mat4d>* upper_mult,
                                    const RawVec<Mat4d>* upper,
                                    const RawVec<Vec4d>* rhs,
                                    RawVec<Vec4d>* out_x,
                                    RawVec<Vec4d>* scratch_y) {
    const size_t n = gen2_vec_size(*inv_diag);
    vec_resize_zero_preserve(*out_x, n);
    vec_resize_zero_preserve(*scratch_y, n);
    if (n == 0) {
        return;
    }

    const Mat4d* inv_ptr = inv_diag->begin;
    const Mat4d* mult_ptr = upper_mult->begin;
    const Mat4d* u_ptr = upper->begin;
    const Vec4d* rhs_ptr = rhs->begin;
    Vec4d* x_ptr = out_x->begin;
    Vec4d* y_ptr = scratch_y->begin;

    // Forward sweep: y[i] = S_i^{-1} * v_i, v_{i+1} = rhs[i+1] - U_i^T * y[i].
    __m256d v = _mm256_loadu_pd(rhs_ptr[0].v);
    for (size_t i = 0; i < n; ++i) {
        if (is_zero_vec4(v)) {
            _mm256_storeu_pd(y_ptr[i].v, _mm256_setzero_pd());
            if (i + 1 == n) {
                break;
            }
            v = _mm256_loadu_pd(rhs_ptr[i + 1].v);
            continue;
        }

        const __m256d yi = mat4_mul_vec4(inv_ptr[i], v);
        _mm256_storeu_pd(y_ptr[i].v, yi);
        if (i + 1 == n) {
            break;
        }

        const Mat4d& ui = u_ptr[i];
        v = _mm256_loadu_pd(rhs_ptr[i + 1].v);
        v = _mm256_fnmadd_pd(lane_bcast<0>(yi), _mm256_loadu_pd(ui.m + 0), v);
        v = _mm256_fnmadd_pd(lane_bcast<1>(yi), _mm256_loadu_pd(ui.m + 4), v);
        v = _mm256_fnmadd_pd(lane_bcast<2>(yi), _mm256_loadu_pd(ui.m + 8), v);
        v = _mm256_fnmadd_pd(lane_bcast<3>(yi), _mm256_loadu_pd(ui.m + 12), v);
    }

    // Backward sweep: x[N-1] = y[N-1], x[i] = y[i] - M_i * x[i+1].
    __m256d x_cur = _mm256_loadu_pd(y_ptr[n - 1].v);
    _mm256_storeu_pd(x_ptr[n - 1].v, x_cur);
    for (size_t i = n - 1; i > 0; --i) {
        const size_t idx = i - 1;
        const __m256d yi = _mm256_loadu_pd(y_ptr[idx].v);
        if (is_zero_vec4(x_cur)) {
            x_cur = yi;
        } else {
            const __m256d mx = mat4_mul_vec4(mult_ptr[idx], x_cur);
            x_cur = _mm256_sub_pd(yi, mx);
        }
        _mm256_storeu_pd(x_ptr[idx].v, x_cur);
    }
}

// Bypass std::_Temporary_buffer heap allocation + fill so std::stable_sort routes directly
// into our hooked zero-allocation in-place AVX2 stable sort.
DT_MS_ABI void dt_gen2_skip_sort_temp_buf(Gen2TempBuf* tb, const void*, int64_t req_len) {
    tb->orig_len = req_len;
    tb->len = 0;
    tb->buf = nullptr;
}

// Fast-skip aligned operator delete when the bypassed temp buffer pointer is null.
DT_MS_ABI void dt_gen2_sort_temp_free(void* ptr, size_t bytes, size_t align) {
    if (ptr != nullptr && dt_ptr_dt_gen2_stock_aligned_delete != nullptr) {
        reinterpret_cast<AlignedDeleteFn>(dt_ptr_dt_gen2_stock_aligned_delete)(ptr, bytes, align);
    }
}

// Zero-allocation, 100% stable ascending sort of Gen-2 256-byte NodeContact records by gap (+0x08).
DT_MS_ABI void dt_gen2_sort_node_contacts(Gen2NodeContactRaw* begin, Gen2NodeContactRaw* end) {
    if (begin == nullptr || end <= begin) {
        return;
    }
    const size_t n = static_cast<size_t>(end - begin);
    if (n <= 1) {
        return;
    }
    if (n <= 24) {
        insertion_sort_256(begin, n);
        return;
    }
    if (n <= 512) {
        sort_contacts_indexed_256(begin, n);
        return;
    }
    inplace_stable_sort_256(begin, n);
}

}  // extern "C"

}  // namespace dt_chain
