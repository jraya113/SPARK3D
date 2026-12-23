#pragma once

#include "spark3d/meshedit/lattice.hpp"

#include <array>
#include <vector>

namespace spark3d::meshedit {

/// The lattice without a body. Every point has a number from 0 in the middle of a wall or rod, and the
/// material is where it is below the level that gives the wanted share.
class LatticeCells {
public:
    explicit LatticeCells(const Lattice& lattice);

    [[nodiscard]] double At(const Vec3& p) const;
    /// The numbers below it take `solidity` of the space.
    [[nodiscard]] double LevelFor(double solidity) const;
    /// About how far a step of 1 in the numbers is, in mm.
    [[nodiscard]] double Scale() const { return scale_; }

private:
    [[nodiscard]] double InCell(const Vec3& p) const; // p along the axes of the cells, in mm

    LatticeCell cell_;
    Vec3 size_;
    Vec3 shift_;
    std::array<Vec3, 3> axes_{};
    std::vector<std::array<Vec3, 2>> rods_; // Of one cell, in mm
    std::vector<double> levels_;            // By share, evenly from 0 to 1
    double scale_ = 1.0;
};

} // namespace spark3d::meshedit
