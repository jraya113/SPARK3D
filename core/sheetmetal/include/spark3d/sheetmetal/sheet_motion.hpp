#pragma once

#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace spark3d::sheetmetal {

/// A line in the middle of a bend, on the side of the sheet that faces the
/// viewer.
struct MovingBendLine {
    int bend = 0; // The row in FlatPattern::bends
    std::uint32_t from = 0;
    std::uint32_t to = 0;
};

/// A bent sheet in triangles, at every step between the folded part and the
/// flat sheet. The face that the unfolding begins with stays where it is in the
/// model.
class SheetMotion {
public:
    struct Step {
        std::vector<std::array<float, 3>> points;
        std::vector<std::array<float, 3>> normals; // Out of the material
    };

    /// All bends open together. `flat` goes from 0 for the folded part to 1 for
    /// the flat sheet.
    [[nodiscard]] Step At(double flat) const;

    // Numbers of points. They are the same at every step.
    [[nodiscard]] const std::vector<std::array<std::uint32_t, 3>>& Triangles() const noexcept { return triangles_; }
    /// The edges of the part.
    [[nodiscard]] const std::vector<std::vector<std::uint32_t>>& Edges() const noexcept { return edges_; }
    [[nodiscard]] const std::vector<MovingBendLine>& BendLines() const noexcept { return bendLines_; }

private:
    friend class SheetMotionBuilder;
    struct Kinematics;
    struct Point {
        kernel::Vec3 at{};
        kernel::Vec3 normal{};
        int region = 0;
        double turn = 0.0; // Around the axis of a bend
    };

    std::shared_ptr<const Kinematics> kinematics_;
    std::vector<Point> points_;
    std::vector<std::array<std::uint32_t, 3>> triangles_;
    std::vector<std::vector<std::uint32_t>> edges_;
    std::vector<MovingBendLine> bendLines_;
};

} // namespace spark3d::sheetmetal
