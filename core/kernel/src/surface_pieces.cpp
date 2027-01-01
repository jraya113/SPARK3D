#include "solid_helpers.hpp"
#include "surface_joining.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepTools.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_Surface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Precision.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// Surfaces as pieces that can be larger than they were.
namespace spark3d::kernel::joining {

namespace {

gp_Pnt Corner(const Piece& p, double u, double v) {
    return p.place.Location().Translated(gp_Vec(p.place.XDirection()) * u + gp_Vec(p.place.YDirection()) * v);
}

bool Overlap(double from, double to, double otherFrom, double otherTo) { return from <= otherTo && otherFrom <= to; }

/// Lets `a` cover `b` too, when they touch. A round one becomes a full turn.
bool Absorb(Piece& a, const Piece& b) {
    double v0 = b.v0, v1 = b.v1;
    if (a.type == GeomAbs_Plane) {
        double u0 = Precision::Infinite(), u1 = -u0;
        v0 = u0;
        v1 = u1;
        for (const double u : {b.u0, b.u1}) {
            for (const double v : {b.v0, b.v1}) {
                const gp_Vec to(a.place.Location(), Corner(b, u, v));
                u0 = std::min(u0, to.Dot(gp_Vec(a.place.XDirection())));
                u1 = std::max(u1, to.Dot(gp_Vec(a.place.XDirection())));
                v0 = std::min(v0, to.Dot(gp_Vec(a.place.YDirection())));
                v1 = std::max(v1, to.Dot(gp_Vec(a.place.YDirection())));
            }
        }
        if (!Overlap(a.u0, a.u1, u0, u1) || !Overlap(a.v0, a.v1, v0, v1)) {
            return false;
        }
        a.u0 = std::min(a.u0, u0);
        a.u1 = std::max(a.u1, u1);
        a.v0 = std::min(a.v0, v0);
        a.v1 = std::max(a.v1, v1);
        return true;
    }
    if (a.type == GeomAbs_Sphere) {
        a.v0 = -0.5 * kPi;
        a.v1 = 0.5 * kPi;
    } else if (a.type == GeomAbs_Torus) {
        if (a.tube >= a.radius) {
            return false;
        }
        a.v1 = a.v0 + 2.0 * kPi;
    } else {
        const auto along = [&a](const gp_Pnt& p) { return gp_Vec(a.place.Location(), p).Dot(gp_Vec(a.place.Direction())); };
        const double slope = a.type == GeomAbs_Cone ? std::cos(a.angle) : 1.0;
        const double slopeOfB = b.type == GeomAbs_Cone ? std::cos(b.angle) : 1.0;
        v0 = along(OnAxis(b, b.v0 * slopeOfB)) / slope;
        v1 = along(OnAxis(b, b.v1 * slopeOfB)) / slope;
        if (v0 > v1) {
            std::swap(v0, v1);
        }
        if (!Overlap(a.v0, a.v1, v0, v1)) {
            return false;
        }
        a.v0 = std::min(a.v0, v0);
        a.v1 = std::max(a.v1, v1);
    }
    a.u1 = a.u0 + 2.0 * kPi;
    return true;
}

} // namespace

Piece PieceOf(const TopoDS_Face& face) {
    Piece p;
    p.face = face;
    const BRepAdaptor_Surface surface(face);
    BRepTools::UVBounds(face, p.u0, p.u1, p.v0, p.v1);
    switch (surface.GetType()) {
    case GeomAbs_Plane: p.place = surface.Plane().Position(); break;
    case GeomAbs_Cylinder:
        p.place = surface.Cylinder().Position();
        p.radius = surface.Cylinder().Radius();
        break;
    case GeomAbs_Cone:
        p.place = surface.Cone().Position();
        p.radius = surface.Cone().RefRadius();
        p.angle = surface.Cone().SemiAngle();
        break;
    case GeomAbs_Sphere:
        p.place = surface.Sphere().Position();
        p.radius = surface.Sphere().Radius();
        break;
    case GeomAbs_Torus:
        p.place = surface.Torus().Position();
        p.radius = surface.Torus().MajorRadius();
        p.tube = surface.Torus().MinorRadius();
        break;
    default: return p;
    }
    p.type = surface.GetType();
    return p;
}

std::vector<Piece> PiecesOf(const std::vector<Shape>& surfaces, const std::vector<std::string>& names) {
    std::vector<Piece> pieces;
    for (std::size_t k = 0; k < surfaces.size(); ++k) {
        const ShapeMap faces = SubShapes(UnwrapShape(surfaces[k]), TopAbs_FACE);
        const std::string name = k < names.size() ? names[k] : std::to_string(k + 1);
        for (int i = 1; i <= faces.Extent(); ++i) {
            pieces.push_back(PieceOf(TopoDS::Face(faces.FindKey(i))));
            pieces.back().name = i > 1 ? name + "." + std::to_string(i) : name;
        }
    }
    return pieces;
}

void Grow(Piece& p, double more) {
    const auto around = [](double& from, double& to, double by) {
        from -= by;
        to += by;
        if (to - from > 2.0 * kPi - 0.05) {
            to = from + 2.0 * kPi;
        }
    };
    switch (p.type) {
    case GeomAbs_Plane:
        p.u0 -= more;
        p.u1 += more;
        p.v0 -= more;
        p.v1 += more;
        break;
    case GeomAbs_Cylinder:
        around(p.u0, p.u1, more / p.radius);
        p.v0 -= more;
        p.v1 += more;
        break;
    case GeomAbs_Cone: {
        const double tip = -p.radius / std::sin(p.angle); // Where its V ends
        const bool isAbove = 0.5 * (p.v0 + p.v1) > tip;
        p.v0 = isAbove ? std::max(tip, p.v0 - more) : p.v0 - more;
        p.v1 = isAbove ? p.v1 + more : std::min(tip, p.v1 + more);
        const double widest = std::max(std::abs(p.radius + p.v0 * std::sin(p.angle)), std::abs(p.radius + p.v1 * std::sin(p.angle)));
        around(p.u0, p.u1, more / std::max(widest, Precision::Confusion()));
        break;
    }
    case GeomAbs_Sphere:
        around(p.u0, p.u1, more / p.radius);
        p.v0 = std::max(-0.5 * kPi, p.v0 - more / p.radius);
        p.v1 = std::min(0.5 * kPi, p.v1 + more / p.radius);
        break;
    case GeomAbs_Torus:
        around(p.u0, p.u1, more / std::max(p.radius, p.tube));
        if (p.tube < p.radius) { // One that crosses its axis stays as it is.
            around(p.v0, p.v1, more / p.tube);
        }
        break;
    default: break;
    }
}

TopoDS_Face FaceOf(Piece p) {
    if (p.type != GeomAbs_Plane) {
        const bool isWhole = p.Turn() > 2.0 * kPi - 1.0e-9;
        p.place.Rotate(p.place.Axis(), p.place.Direct() ? p.u0 : -p.u0);
        p.u1 = isWhole ? 2.0 * kPi : p.Turn();
        p.u0 = 0.0;
        if (p.type == GeomAbs_Torus && p.v1 - p.v0 > 2.0 * kPi - 1.0e-9) {
            p.v0 = 0.0;
            p.v1 = 2.0 * kPi;
        }
    }
    Handle(Geom_Surface) surface;
    switch (p.type) {
    case GeomAbs_Plane: surface = new Geom_Plane(p.place); break;
    case GeomAbs_Cylinder: surface = new Geom_CylindricalSurface(p.place, p.radius); break;
    case GeomAbs_Cone: surface = new Geom_ConicalSurface(p.place, p.angle, p.radius); break;
    case GeomAbs_Sphere: surface = new Geom_SphericalSurface(p.place, p.radius); break;
    case GeomAbs_Torus: surface = new Geom_ToroidalSurface(p.place, p.radius, p.tube); break;
    default: return p.face;
    }
    const BRepBuilderAPI_MakeFace made(surface, p.u0, p.u1, p.v0, p.v1, Precision::Confusion());
    return made.IsDone() ? TopoDS::Face(const_cast<BRepBuilderAPI_MakeFace&>(made).Shape()) : p.face;
}

bool IsSameSurface(const Piece& a, const Piece& b, double nearBy) {
    if (a.type != b.type || !a.IsBasic()) {
        return false;
    }
    const gp_Lin axis = a.Axis();
    switch (a.type) {
    case GeomAbs_Plane: {
        const gp_Pln plane(a.place);
        for (const double u : {b.u0, b.u1}) {
            for (const double v : {b.v0, b.v1}) {
                if (plane.Distance(Corner(b, u, v)) > nearBy) {
                    return false;
                }
            }
        }
        return true;
    }
    case GeomAbs_Cylinder:
        return std::abs(a.radius - b.radius) < nearBy && axis.Distance(OnAxis(b, b.v0)) < nearBy && axis.Distance(OnAxis(b, b.v1)) < nearBy;
    case GeomAbs_Cone: {
        const double reach = std::max(std::abs(b.v0), std::abs(b.v1));
        const bool isTurned = a.place.Direction().Dot(b.place.Direction()) * a.angle * b.angle < 0.0;
        return !isTurned && TipOf(a).Distance(TipOf(b)) < nearBy && std::abs(std::abs(a.angle) - std::abs(b.angle)) * reach < nearBy &&
               axis.Distance(OnAxis(b, reach)) < nearBy;
    }
    case GeomAbs_Sphere: return std::abs(a.radius - b.radius) < nearBy && a.place.Location().Distance(b.place.Location()) < nearBy;
    case GeomAbs_Torus:
        return std::abs(a.radius - b.radius) < nearBy && std::abs(a.tube - b.tube) < nearBy &&
               a.place.Location().Distance(b.place.Location()) < nearBy && axis.Distance(OnAxis(b, b.radius)) < nearBy;
    default: return false;
    }
}

std::vector<Piece> Gathered(std::vector<Piece> pieces, double tolerance) {
    // The largest first, because their places are known best
    std::stable_sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.Turn() * (a.v1 - a.v0) > b.Turn() * (b.v1 - b.v0); });
    for (bool isChanged = true; isChanged;) {
        isChanged = false;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            for (std::size_t k = pieces.size() - 1; k > i; --k) {
                if (IsSameSurface(pieces[i], pieces[k], tolerance) && Absorb(pieces[i], pieces[k])) {
                    pieces[i].name = std::min(pieces[i].name, pieces[k].name); // Whichever of them is larger now
                    pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(k));
                    isChanged = true;
                }
            }
        }
    }
    return pieces;
}

} // namespace spark3d::kernel::joining
