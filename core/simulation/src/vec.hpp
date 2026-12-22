#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace spark3d::simulation {

using kernel::Vec3;

inline Vec3 Plus(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 Times(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
/// The zero vector stays zero.
inline Vec3 Unit(const Vec3& a) {
    const double length = Length(a);
    return length > 0.0 ? Times(a, 1.0 / length) : a;
}
inline std::array<double, 3> Values(const Vec3& a) { return {a.x, a.y, a.z}; }

template <std::size_t N>
using Matrix = std::array<std::array<double, N>, N>;

template <std::size_t N>
struct Eigen {
    std::array<double, N> values{};
    Matrix<N> vectors{}; // One in each row, in the order of the values
};

/// Eigenvalues of a symmetric matrix from the smallest to the largest, by Jacobi rotations.
template <std::size_t N>
Eigen<N> EigenOf(Matrix<N> a) {
    Eigen<N> out;
    for (std::size_t i = 0; i < N; ++i) {
        out.vectors[i][i] = 1.0;
    }
    for (int sweep = 0; sweep < 60; ++sweep) {
        double off = 0.0;
        double all = 0.0;
        for (std::size_t i = 0; i < N; ++i) {
            for (std::size_t j = 0; j < N; ++j) {
                all += a[i][j] * a[i][j];
                off += i == j ? 0.0 : a[i][j] * a[i][j];
            }
        }
        if (off <= 1.0e-30 * all) {
            break;
        }
        for (std::size_t p = 0; p < N; ++p) {
            for (std::size_t q = p + 1; q < N; ++q) {
                if (a[p][q] == 0.0) {
                    continue;
                }
                const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
                const double t = (theta < 0.0 ? -1.0 : 1.0) / (std::abs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0);
                const double s = t * c;
                for (std::size_t k = 0; k < N; ++k) {
                    const double kp = a[k][p];
                    const double kq = a[k][q];
                    a[k][p] = c * kp - s * kq;
                    a[k][q] = s * kp + c * kq;
                }
                for (std::size_t k = 0; k < N; ++k) {
                    const double pk = a[p][k];
                    const double qk = a[q][k];
                    a[p][k] = c * pk - s * qk;
                    a[q][k] = s * pk + c * qk;
                    const double vp = out.vectors[p][k];
                    const double vq = out.vectors[q][k];
                    out.vectors[p][k] = c * vp - s * vq;
                    out.vectors[q][k] = s * vp + c * vq;
                }
            }
        }
    }
    for (std::size_t i = 0; i < N; ++i) {
        out.values[i] = a[i][i];
    }
    for (std::size_t i = 0; i < N; ++i) {
        for (std::size_t j = i + 1; j < N; ++j) {
            if (out.values[j] < out.values[i]) {
                std::swap(out.values[i], out.values[j]);
                std::swap(out.vectors[i], out.vectors[j]);
            }
        }
    }
    return out;
}

} // namespace spark3d::simulation
