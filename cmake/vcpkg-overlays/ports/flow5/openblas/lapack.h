#pragma once

// The LAPACK functions that flow5 calls, on top of OpenBLAS. vcpkg builds OpenBLAS without
// LAPACK, and a complete LAPACK would need a Fortran compiler. This file is found as
// <openblas/lapack.h>, which flow5 includes.

#include <openblas/cblas.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

using lapack_int = int;

namespace spark3d_lapack {

// BLAS for both number types. Matrices are stored by columns.
inline int Largest(int n, const double* x) { return static_cast<int>(cblas_idamax(n, x, 1)); }
inline int Largest(int n, const float* x) { return static_cast<int>(cblas_isamax(n, x, 1)); }
inline void Swap(int n, double* x, double* y, int step) { cblas_dswap(n, x, step, y, step); }
inline void Swap(int n, float* x, float* y, int step) { cblas_sswap(n, x, step, y, step); }
inline void Scale(int n, double by, double* x) { cblas_dscal(n, by, x, 1); }
inline void Scale(int n, float by, float* x) { cblas_sscal(n, by, x, 1); }
inline void Solve(CBLAS_UPLO part, CBLAS_TRANSPOSE trans, CBLAS_DIAG diagonal, int n, int columns, const double* a,
                  int lda, double* b, int ldb) {
    cblas_dtrsm(CblasColMajor, CblasLeft, part, trans, diagonal, n, columns, 1.0, a, lda, b, ldb);
}
inline void Solve(CBLAS_UPLO part, CBLAS_TRANSPOSE trans, CBLAS_DIAG diagonal, int n, int columns, const float* a,
                  int lda, float* b, int ldb) {
    cblas_strsm(CblasColMajor, CblasLeft, part, trans, diagonal, n, columns, 1.0F, a, lda, b, ldb);
}
inline void Subtract(int m, int n, int k, const double* a, const double* b, double* c, int ld) {
    cblas_dgemm(CblasColMajor, CblasNoTrans, CblasNoTrans, m, n, k, -1.0, a, ld, b, ld, 1.0, c, ld);
}
inline void Subtract(int m, int n, int k, const float* a, const float* b, float* c, int ld) {
    cblas_sgemm(CblasColMajor, CblasNoTrans, CblasNoTrans, m, n, k, -1.0F, a, ld, b, ld, 1.0F, c, ld);
}

template <typename T>
T* At(T* a, int lda, int row, int column) {
    return a + row + static_cast<std::ptrdiff_t>(column) * lda;
}

/// Splits the columns in half again and again, so that nearly all the work is matrix products.
/// Returns the first column, from 1, without a pivot, or 0.
template <typename T>
int Factor(int m, int n, T* a, int lda, int* pivots) {
    const int steps = std::min(m, n);
    if (steps == 0) {
        return 0;
    }
    if (n == 1) {
        const int row = Largest(m, a);
        pivots[0] = row + 1;
        if (a[row] == T(0)) {
            return 1;
        }
        std::swap(a[0], a[row]);
        Scale(m - 1, T(1) / a[0], a + 1);
        return 0;
    }
    const int left = std::max(1, steps / 2);
    const int right = n - left;
    int info = Factor(m, left, a, lda, pivots);
    for (int i = 0; i < left; ++i) {
        if (pivots[i] != i + 1) {
            Swap(right, At(a, lda, i, left), At(a, lda, pivots[i] - 1, left), lda);
        }
    }
    Solve(CblasLower, CblasNoTrans, CblasUnit, left, right, a, lda, At(a, lda, 0, left), lda);
    if (m > left) {
        Subtract(m - left, right, left, At(a, lda, left, 0), At(a, lda, 0, left), At(a, lda, left, left), lda);
        const int later = Factor(m - left, right, At(a, lda, left, left), lda, pivots + left);
        if (info == 0 && later > 0) {
            info = later + left;
        }
        for (int i = left; i < steps; ++i) {
            pivots[i] += left;
            if (pivots[i] != i + 1) {
                Swap(left, At(a, lda, i, 0), At(a, lda, pivots[i] - 1, 0), lda);
            }
        }
    }
    return info;
}

template <typename T>
int SolveFactored(char trans, int n, int columns, const T* a, int lda, const int* pivots, T* b, int ldb) {
    if (n <= 0 || columns <= 0) {
        return 0;
    }
    if (trans == 'N' || trans == 'n') {
        for (int i = 0; i < n; ++i) {
            if (pivots[i] != i + 1) {
                Swap(columns, b + i, b + pivots[i] - 1, ldb);
            }
        }
        Solve(CblasLower, CblasNoTrans, CblasUnit, n, columns, a, lda, b, ldb);
        Solve(CblasUpper, CblasNoTrans, CblasNonUnit, n, columns, a, lda, b, ldb);
        return 0;
    }
    if (trans != 'T' && trans != 't' && trans != 'C' && trans != 'c') {
        return -1;
    }
    Solve(CblasUpper, CblasTrans, CblasNonUnit, n, columns, a, lda, b, ldb);
    Solve(CblasLower, CblasTrans, CblasUnit, n, columns, a, lda, b, ldb);
    for (int i = n - 1; i >= 0; --i) {
        if (pivots[i] != i + 1) {
            Swap(columns, b + i, b + pivots[i] - 1, ldb);
        }
    }
    return 0;
}

/// Least squares for at least as many rows as columns, by turning each column onto an axis
/// (Householder). The solution replaces the first rows of `b`. Returns the first column, from 1,
/// that depends on those before it, or 0.
template <typename T>
int LeastSquares(int m, int n, int columns, T* a, int lda, T* b, int ldb) {
    std::vector<T> v(static_cast<std::size_t>(m));
    for (int k = 0; k < n; ++k) {
        T length = T(0);
        for (int i = k; i < m; ++i) {
            v[i] = *At(a, lda, i, k);
            length = std::hypot(length, v[i]);
        }
        if (length == T(0)) {
            return k + 1;
        }
        v[k] += std::copysign(length, v[k]);
        T square = T(0);
        for (int i = k; i < m; ++i) {
            square += v[i] * v[i];
        }
        const auto mirror = [&](T* column) {
            T along = T(0);
            for (int i = k; i < m; ++i) {
                along += v[i] * column[i];
            }
            along *= T(2) / square;
            for (int i = k; i < m; ++i) {
                column[i] -= along * v[i];
            }
        };
        for (int j = k; j < n; ++j) {
            mirror(At(a, lda, 0, j));
        }
        for (int j = 0; j < columns; ++j) {
            mirror(At(b, ldb, 0, j));
        }
    }
    for (int i = 0; i < n; ++i) {
        if (*At(a, lda, i, i) == T(0)) {
            return i + 1;
        }
    }
    Solve(CblasUpper, CblasNoTrans, CblasNonUnit, n, columns, a, lda, b, ldb);
    return 0;
}

} // namespace spark3d_lapack

inline void dgetrf_(const int* m, const int* n, double* a, const int* lda, int* ipiv, int* info) {
    *info = spark3d_lapack::Factor(*m, *n, a, *lda, ipiv);
}
inline void sgetrf_(const int* m, const int* n, float* a, const int* lda, int* ipiv, int* info) {
    *info = spark3d_lapack::Factor(*m, *n, a, *lda, ipiv);
}
inline void dgetrs_(const char* trans, const int* n, const int* nrhs, const double* a, const int* lda, const int* ipiv,
                    double* b, const int* ldb, int* info) {
    *info = spark3d_lapack::SolveFactored(*trans, *n, *nrhs, a, *lda, ipiv, b, *ldb);
}
inline void sgetrs_(const char* trans, const int* n, const int* nrhs, const float* a, const int* lda, const int* ipiv,
                    float* b, const int* ldb, int* info) {
    *info = spark3d_lapack::SolveFactored(*trans, *n, *nrhs, a, *lda, ipiv, b, *ldb);
}
/// The inverse of a factored matrix. Uses its own memory instead of `work`.
inline void dgetri_(const int* n, double* a, const int* lda, const int* ipiv, double* work, const int* lwork,
                    int* info) {
    *info = 0;
    if (*lwork == -1) {
        work[0] = std::max(1, *n);
        return;
    }
    const int size = *n;
    for (int i = 0; i < size; ++i) {
        if (*spark3d_lapack::At(a, *lda, i, i) == 0.0) {
            *info = i + 1;
            return;
        }
    }
    std::vector<double> inverse(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), 0.0);
    for (int i = 0; i < size; ++i) {
        *spark3d_lapack::At(inverse.data(), size, i, i) = 1.0;
    }
    spark3d_lapack::SolveFactored('N', size, size, a, *lda, ipiv, inverse.data(), size);
    for (int column = 0; column < size; ++column) {
        std::copy_n(spark3d_lapack::At(inverse.data(), size, 0, column), size,
                    spark3d_lapack::At(a, *lda, 0, column));
    }
}
/// Only for trans = 'N' and at least as many rows as columns, which is all that flow5 uses.
inline void dgels_(const char* trans, const int* m, const int* n, const int* nrhs, double* a, const int* lda, double* b,
                   const int* ldb, double* work, const int* lwork, int* info) {
    *info = 0;
    if ((*trans != 'N' && *trans != 'n') || *m < *n) {
        *info = -1;
    } else if (*lwork == -1) {
        work[0] = 1;
    } else {
        *info = spark3d_lapack::LeastSquares(*m, *n, *nrhs, a, *lda, b, *ldb);
    }
}
