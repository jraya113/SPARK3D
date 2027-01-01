#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <vector>

namespace spark3d::simulation {

/// How cubes of the same size bend under a load. Shape optimization solves this many times with
/// other stiffnesses, which is much faster with cubes than with the elements of a study.
class CellSolver {
public:
    /// `count` is the size of the grid, and `cells` has the places in it that are filled. X runs fastest.
    CellSolver(const std::array<int, 3>& count, double size, const std::vector<int>& cells, double youngMPa, double poisson);

    /// Places are in mm from the corner of the grid. They may lie a little outside of the filled cells.
    void AddLoad(const kernel::Vec3& at, const kernel::Vec3& force);
    void Hold(const kernel::Vec3& at, const kernel::Vec3& direction);

    /// `stiffness` has a share of Young's modulus for each cell. Cells with 0 are left out.
    /// Starts from the last answer. False when it was cancelled or found no answer.
    [[nodiscard]] bool Solve(const std::vector<double>& stiffness, double tolerance, const std::atomic<bool>* cancel);
    /// N mm. A stiffer part has less.
    [[nodiscard]] double Work() const;
    /// The part of the work that each cell would take with all of its stiffness.
    [[nodiscard]] std::vector<double> CellWork() const;
    /// MPa, von Mises, in the middle of each cell with all of its stiffness.
    [[nodiscard]] std::vector<double> CellStress() const;
    [[nodiscard]] int Rounds() const noexcept { return rounds_; } // Of the last Solve
    /// The filled cell that is nearest to a place, or -1 when none is close.
    [[nodiscard]] int CellAt(const kernel::Vec3& at) const;

private:
    /// The coarser levels from the finest one
    void MakeCoarse(const std::vector<double>& stiffness, const std::array<std::array<std::array<double, 8>, 8>, 8>& kShares);
    /// What the smoothing on each level divides by
    void FindDiagonals();
    /// Solves the coarsest level directly
    void FactorLast();

    static constexpr std::size_t kSize = 24;
    using Values24 = std::array<double, kSize * kSize>;
    struct Spot { // A place in a cell
        std::array<int, 8> nodes{};
        std::array<double, 8> shares{};
    };
    struct Spring {
        Spot spot;
        std::array<double, 3> direction{};
    };
    /// The cells, or two by two by two of those of the level below as one.
    struct Level {
        std::array<int, 3> count{};
        std::vector<int> cells;
        std::vector<int> cellAt;                 // By the place in the grid, or -1
        std::vector<std::array<int, 8>> nodesOf; // Of each cell
        std::vector<std::array<int, 8>> cellsOf; // Of each node, or -1. The corner is the place in the list
        std::vector<int> nodePlaces;             // In the grid of corners
        std::vector<double> scale;               // First level only: the stiffness of each cell
        std::vector<Values24> matrices;          // Other levels only: of each cell
        std::vector<Spring> springs;
        std::vector<double> inverse; // Of the stiffness of each node on its own. 0 without material
        std::vector<Spot> above;     // Where each node is in the next level
        double most = 0.0;           // The largest eigenvalue of inverse * stiffness
        std::vector<double> guess;   // For the next search of it
        std::vector<double> forces, rest, move, way, out; // Only for calculations
    };
    [[nodiscard]] static Level MakeLevel(const std::array<int, 3>& count, const std::vector<int>& cells);
    [[nodiscard]] static int NearestCell(const Level& level, const std::array<double, 3>& place);
    [[nodiscard]] static Spot SpotIn(const Level& level, int cell, const std::array<double, 3>& place);
    [[nodiscard]] const double* MatrixOf(const Level& level, std::size_t cell) const;
    void Prepare(const std::vector<double>& stiffness);
    void Multiply(Level& level, const std::vector<double>& in, std::vector<double>& out) const;
    void Smooth(Level& level, const std::vector<double>& load, std::vector<double>& moved, bool fromZero) const;
    void Improve(std::size_t level, const std::vector<double>& load, std::vector<double>& moved);
    void SolveLast(const std::vector<double>& load, std::vector<double>& moved) const;

    double size_;
    double young_;
    double poisson_;
    Values24 matrix_{};                 // Of a full cell
    std::array<Values24, 8> parts_{};   // The same as a part of a cell of the next level
    std::vector<Level> levels_;
    std::vector<double> last_; // The last level, as a triangle that can be solved at once
    std::vector<double> load_;
    std::vector<double> moved_;
    int rounds_ = 0;
};


} // namespace spark3d::simulation
