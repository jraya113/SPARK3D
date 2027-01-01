#include "small_matrix.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace spark3d::assembly::solving {

std::vector<double> SolveSymmetric(Matrix a, std::vector<double> b) {
    const std::size_t n = b.size();
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j <= i; ++j) {
            double sum = a(i, j);
            for (std::size_t k = 0; k < j; ++k) {
                sum -= a(i, k) * a(j, k);
            }
            if (i != j) {
                a(i, j) = sum / a(j, j);
            } else if (sum > 0.0) {
                a(i, i) = std::sqrt(sum);
            } else {
                return {};
            }
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = 0; k < i; ++k) {
            b[i] -= a(i, k) * b[k];
        }
        b[i] /= a(i, i);
    }
    for (std::size_t i = n; i-- > 0;) {
        for (std::size_t k = i + 1; k < n; ++k) {
            b[i] -= a(k, i) * b[k];
        }
        b[i] /= a(i, i);
    }
    return b;
}

Matrix NullSpace(const Matrix& a, double tolerance) {
    const std::size_t n = a.Columns();
    std::vector<std::vector<double>> rows(a.Rows(), std::vector<double>(n));
    for (std::size_t r = 0; r < a.Rows(); ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            rows[r][c] = a(r, c);
        }
    }
    std::vector<std::vector<double>> mirrors; // Unit vectors, zero before their own step
    const auto reflect = [n](const std::vector<double>& mirror, std::vector<double>& v, std::size_t from) {
        double dot = 0.0;
        for (std::size_t i = from; i < n; ++i) {
            dot += mirror[i] * v[i];
        }
        for (std::size_t i = from; i < n; ++i) {
            v[i] -= 2.0 * dot * mirror[i];
        }
    };
    for (std::size_t step = 0; step < std::min(n, rows.size()); ++step) {
        const auto tail = [&](const std::vector<double>& row) {
            return std::sqrt(std::inner_product(row.begin() + static_cast<std::ptrdiff_t>(step), row.end(),
                                                row.begin() + static_cast<std::ptrdiff_t>(step), 0.0));
        };
        std::size_t best = step;
        for (std::size_t r = step + 1; r < rows.size(); ++r) {
            best = tail(rows[r]) > tail(rows[best]) ? r : best;
        }
        const double size = tail(rows[best]);
        if (size < tolerance) {
            break;
        }
        std::swap(rows[step], rows[best]);
        std::vector<double> mirror = rows[step];
        std::fill(mirror.begin(), mirror.begin() + static_cast<std::ptrdiff_t>(step), 0.0);
        mirror[step] += mirror[step] >= 0.0 ? size : -size;
        const double scale = tail(mirror);
        for (auto& value : mirror) {
            value /= scale;
        }
        for (std::size_t r = step; r < rows.size(); ++r) {
            reflect(mirror, rows[r], step);
        }
        mirrors.push_back(std::move(mirror));
    }
    const std::size_t rank = mirrors.size();
    Matrix out(n, n - rank);
    for (std::size_t c = 0; c < n - rank; ++c) {
        std::vector<double> v(n, 0.0);
        v[rank + c] = 1.0;
        for (std::size_t m = rank; m-- > 0;) {
            reflect(mirrors[m], v, m);
        }
        for (std::size_t i = 0; i < n; ++i) {
            out(i, c) = v[i];
        }
    }
    return out;
}

double Largest(const std::vector<double>& values) {
    double largest = 0.0;
    for (const double v : values) {
        largest = std::max(largest, std::abs(v));
    }
    return largest;
}

Matrix Transposed(const Matrix& a) {
    Matrix out(a.Columns(), a.Rows());
    for (std::size_t r = 0; r < a.Rows(); ++r) {
        for (std::size_t c = 0; c < a.Columns(); ++c) {
            out(c, r) = a(r, c);
        }
    }
    return out;
}

} // namespace spark3d::assembly::solving
