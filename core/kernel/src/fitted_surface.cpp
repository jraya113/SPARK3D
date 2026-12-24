#include "spark3d/kernel/fitted_surface.hpp"

#include "shape_impl.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::kernel {

namespace {

constexpr double kDegree = std::numbers::pi / 180.0;

struct Range {
    double from = 0.0;
    double to = 0.0;

    [[nodiscard]] double Size() const { return to - from; }
};

/// A larger range of angles, in radians, but never more than one turn. The gap that would be left has to be wide
/// enough to see.
Range Around(const Range& degrees, double more) {
    const Range out{degrees.from * kDegree - more, degrees.to * kDegree + more};
    constexpr double kTurn = 2.0 * std::numbers::pi;
    return out.Size() > kTurn - 1.0 * kDegree ? Range{degrees.from * kDegree, degrees.from * kDegree + kTurn} : out;
}

} // namespace

Result<Shape> MakeFittedSurface(const FittedSurface& s) {
    using Out = Result<Shape>;
    using Kind = FittedSurface::Kind;
    const bool hasRadius = s.kind == Kind::Cylinder || s.kind == Kind::Ball || s.kind == Kind::Ring;
    if (hasRadius && !(s.radius > Precision::Confusion())) {
        return Out::Failure("The diameter must be greater than zero");
    }
    if (s.kind == Kind::Ring && !(s.tubeRadius > Precision::Confusion())) {
        return Out::Failure("The radius of the rounding must be greater than zero");
    }
    if (s.kind == Kind::Cone && !(s.angleDegrees > 0.1 && s.angleDegrees < 179.9)) {
        return Out::Failure("The angle of the cone must be between 0 and 180 degrees");
    }
    try {
        const gp_Dir axis(s.place.normal.x, s.place.normal.y, s.place.normal.z);
        const gp_Ax3 place(gp_Pnt(s.place.origin.x, s.place.origin.y, s.place.origin.z), axis,
                           gp_Dir(s.place.xDir.x, s.place.xDir.y, s.place.xDir.z));
        const double more = s.extend;
        Handle(Geom_Surface) surface;
        Range u{s.fromU - more, s.toU + more};
        Range v{s.fromV - more, s.toV + more};
        switch (s.kind) {
        case Kind::Plane: surface = new Geom_Plane(place); break;
        case Kind::Cylinder:
            surface = new Geom_CylindricalSurface(place, s.radius);
            u = Around({s.fromU, s.toU}, more / s.radius);
            break;
        case Kind::Cone: {
            const double half = 0.5 * s.angleDegrees * kDegree;
            surface = new Geom_ConicalSurface(place, half, 0.0);
            // Along the side of the cone, and not past its tip
            v = {std::max(0.0, s.fromV / std::cos(half) - more), s.toV / std::cos(half) + more};
            u = Around({s.fromU, s.toU}, more / std::max(Precision::Confusion(), v.to * std::sin(half)));
            break;
        }
        case Kind::Ball:
            surface = new Geom_SphericalSurface(place, s.radius);
            u = Around({s.fromU, s.toU}, more / s.radius);
            v = {std::max(-90.0 * kDegree, s.fromV * kDegree - more / s.radius), std::min(90.0 * kDegree, s.toV * kDegree + more / s.radius)};
            break;
        case Kind::Ring:
            u = Around({s.fromU, s.toU}, more / s.radius);
            v = Around({s.fromV, s.toV}, more / s.tubeRadius);
            if (s.tubeRadius > s.radius - Precision::Confusion()) {
                // The rounded edge of a small pin. Only the outside of such a tube, up to the axis, is of use.
                const double most = std::acos(std::max(-1.0, -s.radius / s.tubeRadius)) - 1.0e-6;
                const double turn = 2.0 * std::numbers::pi * std::round(0.5 * (v.from + v.to) / (2.0 * std::numbers::pi));
                v = {std::max(v.from - turn, -most), std::min(v.to - turn, most)};
            }
            // The library refuses a tube that just touches the axis.
            surface = new Geom_ToroidalSurface(place, s.radius, std::abs(s.tubeRadius - s.radius) < 1.0e-8 ? s.tubeRadius + 1.0e-8 : s.tubeRadius);
            break;
        }
        if (!(u.Size() > 1.0e-6 && v.Size() > 1.0e-6)) {
            return Out::Failure("Nothing is left of the surface");
        }
        BRepBuilderAPI_MakeFace face(surface, u.from, u.to, v.from, v.to, Precision::Confusion());
        if (!face.IsDone() || !BRepCheck_Analyzer(face.Face()).IsValid()) {
            return Out::Failure("The surface could not be made");
        }
        TopoDS_Face made = face.Face();
        if (s.inward && s.kind != Kind::Plane) {
            made.Reverse();
        }
        return Out::Success(WrapShape(made));
    } catch (const Standard_Failure&) {
        return Out::Failure("The surface could not be made");
    }
}

} // namespace spark3d::kernel
