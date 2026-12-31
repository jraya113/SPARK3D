#pragma once

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <BRepFilletAPI_LocalOperation.hxx>
#include <TopoDS_Shape.hxx>

#include <functional>
#include <optional>
#include <vector>

// Private to core/kernel: what fillets and chamfers share beside the work of the library.
namespace spark3d::kernel::detail {

/// How much a fillet or a chamfer takes away or adds across an edge, by the angle between the directions of its two faces.
/// Less than zero when it cannot be told.
using CrossSection = std::function<double(double turn)>;

[[nodiscard]] double RoundCrossSection(double turn, double radius);

/// An edge that sticks out only loses material, and one in a corner only gains some, about as much as `section` says. `size` is
/// the radius or distance. The
/// library makes damaged bodies without a warning when a rounding is too large for the faces around it.
[[nodiscard]] bool ChangesOnlyEdges(
    const TopoDS_Shape& body, const BRepFilletAPI_LocalOperation& work, const TopoDS_Shape& made, double size,
    const CrossSection& section);

/// Runs work on edges that was refused again on the body with its divided faces merged. Nothing when there was nothing to
/// merge, or when a selected edge only divides a face.
using EdgeWork = std::function<Result<Shape>(const Shape& body, const std::vector<int>& edges, TopologyHistory* history)>;
[[nodiscard]] std::optional<Result<Shape>> OnMergedFaces(
    const Shape& solid, const std::vector<int>& edges, TopologyHistory* history, const EdgeWork& work);

} // namespace spark3d::kernel::detail
