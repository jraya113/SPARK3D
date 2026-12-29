#pragma once

#include "spark3d/simulation/probe.hpp"
#include "spark3d/simulation/results.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace spark3d::simulation {

/// A place on the surface of the mesh, between three of its nodes.
struct SurfacePlace {
    std::array<int, 3> nodes{};
    std::array<double, 3> weights{}; // Add up to 1
    kernel::Vec3 at;                 // On the body before it moves
    double distance = 0.0;           // mm, from the point that was asked for
};

/// The place on the surface of the body that is closest to a point. An empty `bodyId` looks at all
/// bodies. Nothing when the result has no such surface, as in a flow study.
[[nodiscard]] std::optional<SurfacePlace> ClosestOnSurface(const StudyResult& result, std::string_view bodyId, const kernel::Vec3& point);

/// A value between the nodes, from one value for each node.
[[nodiscard]] double ValueAt(const std::vector<double>& values, const SurfacePlace& place);

/// What a probe reads. Nothing when the step does not have the quantity, or the probe's body has no surface.
[[nodiscard]] std::optional<double> ReadProbe(const StudyResult& result, std::size_t step, Quantity quantity, const Probe& probe);

} // namespace spark3d::simulation
