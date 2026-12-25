#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <TopoDS_Shape.hxx>

#include <optional>
#include <vector>

// What is known about a copy of a shape without measuring it. Only for the sources of this module.
namespace spark3d::kernel {

/// Nothing when the shape is no copy, or when it has to be measured itself.
[[nodiscard]] std::optional<std::vector<FaceInfo>> FacesOfCopy(const Shape& shape);
[[nodiscard]] std::optional<std::vector<EdgeInfo>> EdgesOfCopy(const Shape& shape);
[[nodiscard]] std::optional<double> VolumeOfCopy(const Shape& shape);
[[nodiscard]] std::optional<BoundingBox> BoundsOfCopy(const Shape& shape);

/// How KernelAdapter measures the box around a shape.
[[nodiscard]] BoundingBox BoundsOf(const TopoDS_Shape& shape);
/// True for an edge that is only a point, such as the pole of a ball.
[[nodiscard]] bool IsWithoutLength(const TopoDS_Shape& edge);

} // namespace spark3d::kernel
