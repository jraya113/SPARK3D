#pragma once

// Which sizes a view shows, and which bodies they belong to. Private to core/drawing.

#include "spark3d/drawing/view_geometry.hpp"

#include "view_compute.hpp"

#include <Bnd_Box.hxx>
#include <TopoDS_Shape.hxx>

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::drawing::detail {

/// The bodies that a view is limited to, or empty for all of them.
using Choice = std::set<std::string>;

inline constexpr double kTouch = 1.0e-3; // mm between things that count as touching

/// Whether two states of a part have all their corners in the same places.
[[nodiscard]] bool StandAlike(const TopoDS_Shape& a, const TopoDS_Shape& b);

/// Adds the sizes that lie in the plane of the view.
void AddSizes(const std::vector<ModelDimension>& dimensions, const std::function<bool(const ModelDimension&)>& isShown, const Frame& frame, ViewGeometry& out);

[[nodiscard]] Bnd_Box BoxAround(const TopoDS_Shape& shape);

[[nodiscard]] double DistanceBetween(const TopoDS_Shape& a, const TopoDS_Shape& b);

/// The places on the model that a size holds on to.
[[nodiscard]] std::vector<Vec3> PointsOf(const ModelSize& size);

/// The bodies that all of these points are on, or closest to. More than one where they touch. None when
/// no body reaches all of the points.
[[nodiscard]] Choice OwnersOf(const std::vector<Vec3>& points, const std::vector<Body>& bodies, const std::vector<Bnd_Box>& boxes);

[[nodiscard]] bool HaveCommon(const Choice& a, const Choice& b);

} // namespace spark3d::drawing::detail
