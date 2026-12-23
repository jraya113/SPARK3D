#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace spark3d::simulation {

/// One equation for each cell of a box of cells, which ties it to its six neighbours:
/// middle * x = the sum of low[a] * (x of the neighbour before it along a) + high[a] * (x of the one after it) + right.
/// There is an empty layer before the first cell and after the last one, so that every neighbour exists.
class AirSystem {
public:
    explicit AirSystem(const std::array<std::size_t, 3>& count);

    [[nodiscard]] std::size_t Size() const { return size_; }
    /// The place of a cell in the arrays below.
    [[nodiscard]] std::size_t Place(std::size_t cell) const { return cell + step_[2]; }
    /// All coefficients 0, and x = 0 where the caller sets nothing.
    void Clear();

    std::vector<double> middle;
    std::array<std::vector<double>, 3> low;
    std::array<std::vector<double>, 3> high;
    std::vector<double> right;

    /// Solves along rows of cells, one direction after the other. Enough for speeds, whose cells hardly depend on far ones.
    void Sweep(std::vector<double>& x, int times);
    /// Conjugate gradients, for low[a] of a cell equal to high[a] of the one before it. Stops when what is left of
    /// the error is `reduction` of what it was. `x` has one value for each cell.
    int SolveSymmetric(std::vector<double>& x, double reduction, int most);
    /// Stabilized biconjugate gradients, for all others.
    int Solve(std::vector<double>& x, double reduction, int most);

private:
    void Factor(double modified);
    void Precondition(const std::vector<double>& r, std::vector<double>& z) const;
    void Multiply(const std::vector<double>& x, std::vector<double>& out) const;
    void Load(const std::vector<double>& x);
    void Store(std::vector<double>& x) const;

    std::array<std::size_t, 3> count_{};
    std::array<std::size_t, 3> step_{};
    std::size_t size_ = 0;
    std::vector<double> x_;
    std::vector<double> inverse_; // Of the diagonal of the incomplete factors
};

} // namespace spark3d::simulation
