#pragma once

#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/machining/machine.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace spark3d::machining {

/// How deep a tool can go beside and above a part without cutting into it. Exact for the triangles.
class DropCutter {
public:
    /// With an `allowance`, the tool also stays this far away from the part.
    DropCutter(const kernel::Triangles& part, const Tool& tool, double allowance);

    /// The lowest height of the tip here. Minus infinity where the tool does not meet the part.
    [[nodiscard]] double TipAt(double x, double y) const;

private:
    struct Facet {
        std::array<kernel::Vec3, 3> corners{};
        double top = 0.0;
        kernel::Vec3 normal{}; // Upwards. All 0 for one that stands upright
    };

    void Sort(const kernel::Triangles& part);
    void DropOnFace(const Facet& facet, double x, double y, double& tip) const;
    void DropOnEdge(const kernel::Vec3& a, const kernel::Vec3& b, double x, double y, double& tip) const;
    [[nodiscard]] double Lift(double fromAxis) const;

    double radius_;
    double corner_;
    double allowance_;
    double left_ = 0.0;
    double front_ = 0.0;
    double tile_ = 1.0;
    int columns_ = 0;
    int rows_ = 0;
    std::vector<Facet> facets_; // The highest first
    std::vector<std::vector<std::uint32_t>> near_; // For each square, the facets that a tool in it can meet
};

} // namespace spark3d::machining
