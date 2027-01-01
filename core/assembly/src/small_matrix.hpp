#pragma once

#include <cstddef>
#include <vector>

namespace spark3d::assembly::solving {

class Matrix {
public:
    Matrix(std::size_t rows, std::size_t columns) : rows_(rows), columns_(columns), values_(rows * columns, 0.0) {}
    [[nodiscard]] std::size_t Rows() const { return rows_; }
    [[nodiscard]] std::size_t Columns() const { return columns_; }
    double& operator()(std::size_t row, std::size_t column) { return values_[row * columns_ + column]; }
    double operator()(std::size_t row, std::size_t column) const { return values_[row * columns_ + column]; }

private:
    std::size_t rows_;
    std::size_t columns_;
    std::vector<double> values_;
};

/// Solves the symmetric system a * x = b by Cholesky. Empty when `a` is not positive definite.
[[nodiscard]] std::vector<double> SolveSymmetric(Matrix a, std::vector<double> b);

/// Splits the space that the rows of `a` do and do not reach, by Householder steps that take the
/// largest remaining row first. The columns of the result are directions x with a * x = 0.
[[nodiscard]] Matrix NullSpace(const Matrix& a, double tolerance);

[[nodiscard]] double Largest(const std::vector<double>& values);

/// Rows become columns.
[[nodiscard]] Matrix Transposed(const Matrix& a);

} // namespace spark3d::assembly::solving
