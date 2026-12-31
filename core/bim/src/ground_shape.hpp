#pragma once

#include "polygon.hpp"
#include "spark3d/bim/bim_types.hpp"

#include <array>
#include <cstdint>
#include <vector>

/// The shapes of the ground and of lines on it
namespace spark3d::bim {

/// The height of the ground between measured points
class GroundHeights {
public:
    /// `otherwise` is the height outside of the points.
    GroundHeights(std::vector<Vec3> points, double otherwise);
    [[nodiscard]] bool IsEmpty() const { return triangles_.empty(); }
    [[nodiscard]] double At(const Point2& p) const;
    [[nodiscard]] const std::vector<Vec3>& Points() const { return points_; }
    [[nodiscard]] const std::vector<std::array<std::uint32_t, 3>>& Triangles() const { return triangles_; }

private:
    std::vector<Vec3> points_;
    std::vector<std::array<std::uint32_t, 3>> triangles_;
    double otherwise_ = 0.0;
};

/// Where the ground is taken away, from this height upward
struct GroundPit {
    Loop edge;
    double bottom = 0.0;
};

struct GroundShape {
    ElementMesh mesh; // Closed, with a flat bottom `depth` below the lowest point
    double dugOut = 0.0; // m3
};
[[nodiscard]] GroundShape MakeGround(const std::vector<Vec3>& points, double depth, const std::vector<GroundPit>& pits);

/// A flat band along a closed line, a little above the ground. With `gap`, in pieces of one meter with this much between them.
void AddRibbon(ElementMesh& mesh, const Loop& edge, double width, double gap, const GroundHeights& ground);

/// The line at this distance inside a counterclockwise one
[[nodiscard]] Loop Inset(const Loop& edge, double distance);
[[nodiscard]] bool CrossesItself(const Loop& edge);
[[nodiscard]] bool Holds(const Loop& edge, const Point2& p);
[[nodiscard]] double DistanceTo(const Loop& edge, const Point2& p);

} // namespace spark3d::bim
