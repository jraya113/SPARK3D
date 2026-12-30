#pragma once

#include "spark3d/simulation/results.hpp"

#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace spark3d::simulation {

/// A flat cut through solved bodies. The side that `normal` points to is taken away.
struct CutPlane {
    kernel::Vec3 normal{1.0, 0.0, 0.0}; // Of length 1
    double offset = 0.0;                // mm along the normal, from the origin of the model
};

/// What stays of the bodies after a cut. Its points lie on edges of the mesh, so that they can also be
/// found on the moved body, for every step and quantity.
struct BodyCut {
    struct Point {
        int a = 0;
        int b = 0;
        double t = 0.0; // From node a, with 0, to node b, with 1
    };
    std::vector<Point> points;
    std::vector<std::array<int, 3>> outside; // On the surface of the bodies
    std::vector<std::array<int, 3>> inside;  // On the cut

    [[nodiscard]] std::vector<double> Values(const std::vector<double>& ofNodes) const;
    [[nodiscard]] std::vector<kernel::Vec3> Places(const std::vector<kernel::Vec3>& ofNodes) const;
};

/// Cuts the bodies where they are before they move. An empty `bodyId` takes all of them.
[[nodiscard]] BodyCut CutBodies(const StudyResult& result, std::string_view bodyId, const CutPlane& plane);

/// Where a line meets triangles first.
struct LineHit {
    std::array<int, 3> points{};
    std::array<double, 3> weights{}; // Add up to 1
    double distance = 0.0;           // In lengths of `direction`
};
[[nodiscard]] std::optional<LineHit> FirstHit(const std::vector<kernel::Vec3>& points, const std::vector<std::array<int, 3>>& triangles,
                                              const kernel::Vec3& from, const kernel::Vec3& direction);

} // namespace spark3d::simulation
