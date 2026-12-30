#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

enum class ConstraintAxis { X, Y, Z };

/// Pure headless C++20 Parametric Constraint & Join Solver (zero Qt).
/// Implements Revit-style Trim/Join Corner (TR), Equal Spacing (EQ),
/// and Locked Dimension Offset constraints.
class BimConstraintSolver {
public:
    /// Revit `TR` (Trim/Extend to Corner): extends or trims two perpendicular walls
    /// so they meet cleanly at their intersection corner.
    static Result<Vec3> TrimJoinWallsToCorner(
        IfcDocument& doc,
        std::string_view wallAId,
        std::string_view wallBId);

    /// Revit `EQ` constraint: distributes `elementIds` evenly along `axis`
    /// keeping the first and last element centers fixed as anchors.
    /// Returns the number of elements repositioned.
    static Result<int> SolveEqualSpacing(
        IfcDocument& doc,
        const std::vector<std::string>& elementIds,
        ConstraintAxis axis);

    /// Locked dimension offset: moves `movingId` so its center along `axis`
    /// is exactly `offsetM` away from `anchorId`'s center.
    static Result<bool> ApplyLockedOffset(
        IfcDocument& doc,
        std::string_view movingId,
        std::string_view anchorId,
        ConstraintAxis axis,
        double offsetM);
};

} // namespace spark3d::bim
