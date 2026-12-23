#pragma once

#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace spark3d::simulation {

/// By elimination with row swaps. The matrix must have an inverse.
template <std::size_t N>
Matrix<N> InverseOf(Matrix<N> a) {
    Matrix<N> out{};
    for (std::size_t i = 0; i < N; ++i) {
        out[i][i] = 1.0;
    }
    for (std::size_t c = 0; c < N; ++c) {
        std::size_t pivot = c;
        for (std::size_t r = c + 1; r < N; ++r) {
            pivot = std::abs(a[r][c]) > std::abs(a[pivot][c]) ? r : pivot;
        }
        std::swap(a[c], a[pivot]);
        std::swap(out[c], out[pivot]);
        const double scale = 1.0 / a[c][c];
        for (std::size_t k = 0; k < N; ++k) {
            a[c][k] *= scale;
            out[c][k] *= scale;
        }
        for (std::size_t r = 0; r < N; ++r) {
            if (r == c) {
                continue;
            }
            const double factor = a[r][c];
            for (std::size_t k = 0; k < N; ++k) {
                a[r][k] -= factor * a[c][k];
                out[r][k] -= factor * out[c][k];
            }
        }
    }
    return out;
}

inline std::array<double, 6> Product(const Matrix<6>& m, const std::array<double, 6>& v) {
    std::array<double, 6> out{};
    for (std::size_t i = 0; i < 6; ++i) {
        for (std::size_t j = 0; j < 6; ++j) {
            out[i] += m[i][j] * v[j];
        }
    }
    return out;
}

/// The two axes of each entry in the order XX, YY, ZZ, XY, YZ, ZX.
inline constexpr std::array<std::array<std::size_t, 2>, 6> kPairs{{{0, 0}, {1, 1}, {2, 2}, {0, 1}, {1, 2}, {2, 0}}};

/// A symmetric tensor along other axes. `turn` gives the share of old axis k in new axis i.
inline std::array<double, 6> Turn(const std::array<double, 6>& s, const Matrix<3>& turn) {
    const Matrix<3> m{{{s[0], s[3], s[5]}, {s[3], s[1], s[4]}, {s[5], s[4], s[2]}}};
    std::array<double, 6> out{};
    for (std::size_t p = 0; p < 6; ++p) {
        for (std::size_t k = 0; k < 3; ++k) {
            for (std::size_t l = 0; l < 3; ++l) {
                out[p] += turn[kPairs[p][0]][k] * m[k][l] * turn[kPairs[p][1]][l];
            }
        }
    }
    return out;
}

/// A symmetric tensor of the model along these axes.
inline std::array<double, 6> InAxes(const std::array<double, 6>& s, const std::array<Vec3, 3>& axes) {
    return Turn(s, {{Values(axes[0]), Values(axes[1]), Values(axes[2])}});
}

/// The way back.
inline std::array<double, 6> FromAxes(const std::array<double, 6>& s, const std::array<Vec3, 3>& axes) {
    return Turn(s, {{{axes[0].x, axes[1].x, axes[2].x}, {axes[0].y, axes[1].y, axes[2].y}, {axes[0].z, axes[1].z, axes[2].z}}});
}

/// A stiffness that is given along these axes, along those of the model.
inline Matrix<6> Turned(const Matrix<6>& c, const std::array<Vec3, 3>& axes) {
    Matrix<6> out{};
    for (std::size_t j = 0; j < 6; ++j) {
        std::array<double, 6> strain{}; // One of the model, with half of the shear angle
        strain[j] = j < 3 ? 1.0 : 0.5;
        auto inside = InAxes(strain, axes);
        for (std::size_t i = 3; i < 6; ++i) {
            inside[i] *= 2.0;
        }
        const auto stress = FromAxes(Product(c, inside), axes);
        for (std::size_t i = 0; i < 6; ++i) {
            out[i][j] = stress[i];
        }
    }
    return out;
}

} // namespace spark3d::simulation
