#include "spark3d/kernel/print_features.hpp"

#include "print_shapes.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <ElSLib.hxx>
#include <gp_Cylinder.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <set>

namespace spark3d::kernel {

namespace {

using Change = Result<BodyChange>;

/// The wall of a hole. It can have several faces, such as two halves.
struct Hole {
    std::vector<int> faces;
    gp_Ax1 axis;
    double radius = 0.0;
    double from = 0.0; // Along the axis
    double to = 0.0;
};

std::optional<Hole> HoleOf(const Shape& body, int face) {
    if (!IsHoleWall(body, face)) {
        return std::nullopt;
    }
    const auto wall = DescribeCylinderFace(body, face);
    if (!wall) {
        return std::nullopt;
    }
    return Hole{{face}, gp_Ax1(ToPoint(wall.value.axis.origin), ToDirection(wall.value.axis.direction)), wall.value.radius, 0.0, wall.value.length};
}

/// True when both are walls of one hole. Then the first one takes in the other.
bool Join(Hole& hole, const Hole& other) {
    if (std::abs(hole.radius - other.radius) > kNear || !hole.axis.IsCoaxial(other.axis, 1.0e-6, kNear)) {
        return false;
    }
    const double start = gp_Vec(hole.axis.Location(), other.axis.Location()).Dot(gp_Vec(hole.axis.Direction()));
    const double length = other.to * hole.axis.Direction().Dot(other.axis.Direction());
    const double from = std::min(start, start + length), to = std::max(start, start + length);
    if (from > hole.to + kNear || to < hole.from - kNear) {
        return false;
    }
    hole.from = std::min(hole.from, from);
    hole.to = std::max(hole.to, to);
    hole.faces.insert(hole.faces.end(), other.faces.begin(), other.faces.end());
    return true;
}

/// Seen along the axis: up, as far as the hole lets it, and to the side.
struct Directions {
    gp_Dir up;
    gp_Dir side;
};
Directions DirectionsOf(const Hole& hole, const gp_Dir& up) {
    const gp_Dir side = hole.axis.Direction().Crossed(up);
    return {side.Crossed(hole.axis.Direction()), side};
}

/// True when the wall is there at both ends of the roof and at its middle. It is not for the lower half of a slot
/// or for a rounded inside corner.
bool HasTop(const ShapeMap& faces, const Hole& hole, const Directions& way) {
    constexpr double k = std::numbers::sqrt2 / 2.0;
    const std::array directions{gp_Vec(way.up), gp_Vec(way.up) * k + gp_Vec(way.side) * k, gp_Vec(way.up) * k - gp_Vec(way.side) * k};
    return std::ranges::all_of(directions, [&](const gp_Vec& out) {
        return std::ranges::any_of(hole.faces, [&](int index) {
            const TopoDS_Face face = TopoDS::Face(faces.FindKey(index + 1));
            const BRepAdaptor_Surface surface(face);
            const BRepTopAdaptor_FClass2d inside(face, 1.0e-6);
            return std::ranges::any_of(std::array{0.5, 0.25, 0.75, 0.1, 0.9}, [&](double share) {
                const double at = hole.from + share * (hole.to - hole.from);
                const gp_Pnt p = hole.axis.Location().Translated(gp_Vec(hole.axis.Direction()) * at + out * hole.radius);
                double u = 0.0, v = 0.0;
                ElSLib::Parameters(surface.Cylinder(), p, u, v);
                return inside.Perform(gp_Pnt2d(u, v), true) != TopAbs_OUT; // The seam may be on top.
            });
        });
    });
}

/// True when an end of the hole lies in a plane across it, so that its roof can end there too.
bool EndsFlat(const ShapeMap& faces, const Hole& hole, double end) {
    for (const int index : hole.faces) {
        const ShapeMap edges = SubShapes(faces.FindKey(index + 1), TopAbs_EDGE);
        for (int i = 1; i <= edges.Extent(); ++i) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(edges.FindKey(i)));
            if (std::ranges::all_of(std::array{0.0, 0.2, 0.5, 0.7, 1.0}, [&](double t) {
                    const gp_Pnt p = curve.Value(curve.FirstParameter() + t * (curve.LastParameter() - curve.FirstParameter()));
                    return std::abs(gp_Vec(hole.axis.Location(), p).Dot(gp_Vec(hole.axis.Direction())) - end) < 1.0e-4;
                })) {
                return true;
            }
        }
    }
    return false;
}

TopoDS_Shape RoofOf(const ShapeMap& faces, const Hole& hole, const Directions& way, bool flat) {
    constexpr double k = std::numbers::sqrt2 / 2.0;
    std::vector<Vec2> corners{{0.0, 0.0}, {k, k}};
    if (flat) {
        corners.push_back({std::numbers::sqrt2 - 1.0, 1.0});
        corners.push_back({1.0 - std::numbers::sqrt2, 1.0});
    } else {
        corners.push_back({0.0, std::numbers::sqrt2});
    }
    corners.push_back({-k, k});
    // Where the hole comes out of a round face, its roof comes out farther away than the hole itself.
    const double from = hole.from - (EndsFlat(faces, hole, hole.from) ? 0.0 : hole.radius);
    const double to = hole.to + (EndsFlat(faces, hole, hole.to) ? 0.0 : hole.radius);
    const gp_Vec along(hole.axis.Direction());
    std::vector<gp_Pnt> points;
    for (const auto& c : corners) {
        points.push_back(hole.axis.Location().Translated(along * from + (gp_Vec(way.side) * c.u + gp_Vec(way.up) * c.v) * hole.radius));
    }
    return print::Prism(points, along * (to - from));
}

} // namespace

Result<BodyChange> MakeTeardrops(const Shape& body, const TeardropSpec& spec) {
    return Guarded("The holes could not get a roof", [&]() {
        constexpr double kFlat = 0.02; // About one degree
        const gp_Dir up = ToDirection(spec.up);
        const ShapeMap faces = SubShapes(UnwrapShape(body), TopAbs_FACE);
        const std::set<int> wanted(spec.faces.begin(), spec.faces.end());
        std::vector<Hole> holes;
        for (int i = 0; i < faces.Extent(); ++i) {
            const auto wall = HoleOf(body, i);
            if (!wall || std::abs(wall->axis.Direction().Dot(up)) > kFlat) {
                if (wanted.contains(i)) {
                    return Change::Failure(wall ? "This hole does not lie flat in the printer. Choose another direction for up"
                                                : "Select the walls of round holes");
                }
                continue;
            }
            if (std::ranges::none_of(holes, [&](Hole& hole) { return Join(hole, *wall); })) {
                holes.push_back(*wall);
            }
        }
        std::vector<TopoDS_Shape> roofs;
        for (const auto& hole : holes) {
            const bool isPicked = std::ranges::any_of(hole.faces, [&](int face) { return wanted.contains(face); });
            if (wanted.empty() ? 2.0 * hole.radius < spec.smallest - kNear : !isPicked) {
                continue;
            }
            const auto way = DirectionsOf(hole, up);
            if (HasTop(faces, hole, way)) {
                roofs.push_back(RoofOf(faces, hole, way, spec.flat));
            } else if (isPicked) {
                return Change::Failure("This hole has no round top");
            }
        }
        if (roofs.empty()) {
            return Change::Failure("The body has no round holes of this size that lie flat in the printer");
        }
        const auto cut = print::United(roofs);
        return cut ? Change::Success({{}, cut.value, 0.0}) : Change::Failure(cut.error);
    });
}

} // namespace spark3d::kernel
