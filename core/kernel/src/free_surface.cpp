#include "spark3d/kernel/free_surface.hpp"

#include "height_spline.hpp"
#include "occt_helpers.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Tool.hxx>
#include <Geom2dAPI_PointsToBSpline.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <Precision.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Shape.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace spark3d::kernel {

namespace {

constexpr const char* kFailure = "The freeform surface could not be made";

std::array<double, 4> Pieces(double t) {
    const double s = 1.0 - t;
    return {s * s * s / 6.0, (3.0 * t * t * t - 6.0 * t * t + 4.0) / 6.0, (-3.0 * t * t * t + 3.0 * t * t + 3.0 * t + 1.0) / 6.0, t * t * t / 6.0};
}
std::array<double, 4> Slopes(double t) {
    const double s = 1.0 - t;
    return {-0.5 * s * s, 0.5 * (3.0 * t * t - 4.0 * t), 0.5 * (-3.0 * t * t + 2.0 * t + 1.0), 0.5 * t * t};
}

Vec3 Across(const Plane3& p) {
    const Vec3 &n = p.normal, &x = p.xDir;
    return {n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
}
double DotOf(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

occ::handle<Geom2d_BSplineCurve> LineThrough(const std::vector<Vec2>& points, double tolerance) {
    NCollection_Array1<gp_Pnt2d> all(1, static_cast<int>(points.size()));
    for (std::size_t i = 0; i < points.size(); ++i) {
        all.SetValue(static_cast<int>(i) + 1, gp_Pnt2d(points[i].u, points[i].v));
    }
    if (points.size() == 2) {
        NCollection_Array1<double> knots(1, 2);
        knots.SetValue(1, 0.0);
        knots.SetValue(2, 1.0);
        NCollection_Array1<int> counts(1, 2);
        counts.Init(2);
        return new Geom2d_BSplineCurve(all, knots, counts, 1);
    }
    const Geom2dAPI_PointsToBSpline line(all, 3, 5, GeomAbs_C2, tolerance);
    return line.IsDone() ? line.Curve() : occ::handle<Geom2d_BSplineCurve>{};
}

} // namespace

occ::handle<Geom_BSplineSurface> SplineOf(const HeightSurface& s) {
    const int nx = s.piecesX + 3, ny = s.piecesY + 3;
    NCollection_Array2<gp_Pnt> poles(1, nx, 1, ny);
    const Vec3 across = Across(s.place);
    for (int i = 0; i < nx; ++i) {
        for (int j = 0; j < ny; ++j) {
            const double x = s.fromX + (i - 1) * s.stepX, y = s.fromY + (j - 1) * s.stepY;
            const double h = s.heights[static_cast<std::size_t>(i * ny + j)];
            const auto& [o, n, a] = s.place;
            poles.SetValue(i + 1, j + 1, gp_Pnt(o.x + x * a.x + y * across.x + h * n.x, o.y + x * a.y + y * across.y + h * n.y, o.z + x * a.z + y * across.z + h * n.z));
        }
    }
    const auto knots = [](double from, double step, int pieces) {
        NCollection_Array1<double> all(1, pieces + 7);
        for (int i = 0; i < pieces + 7; ++i) {
            all.SetValue(i + 1, from + (i - 3) * step);
        }
        return all;
    };
    NCollection_Array1<int> countsX(1, s.piecesX + 7), countsY(1, s.piecesY + 7);
    countsX.Init(1);
    countsY.Init(1);
    const occ::handle<Geom_BSplineSurface> made =
        new Geom_BSplineSurface(poles, knots(s.fromX, s.stepX, s.piecesX), knots(s.fromY, s.stepY, s.piecesY), countsX, countsY, 3, 3);
    // Other programs expect surfaces that start and end at their first and last control points.
    made->Segment(s.fromX, s.fromX + s.piecesX * s.stepX, s.fromY, s.fromY + s.piecesY * s.stepY);
    return made;
}

HeightSurface::Values HeightSurface::At(double x, double y) const {
    const double insideX = std::clamp(x, fromX, fromX + piecesX * stepX), insideY = std::clamp(y, fromY, fromY + piecesY * stepY);
    const double u = (insideX - fromX) / stepX, v = (insideY - fromY) / stepY;
    const int i = std::clamp(static_cast<int>(u), 0, piecesX - 1), j = std::clamp(static_cast<int>(v), 0, piecesY - 1);
    const auto px = Pieces(u - i), py = Pieces(v - j), sx = Slopes(u - i), sy = Slopes(v - j);
    Values out;
    for (std::size_t a = 0; a < 4; ++a) {
        for (std::size_t b = 0; b < 4; ++b) {
            const double h = heights[static_cast<std::size_t>((i + static_cast<int>(a)) * (piecesY + 3) + j) + b];
            out.height += h * px[a] * py[b];
            out.slopeX += h * sx[a] * py[b] / stepX;
            out.slopeY += h * px[a] * sy[b] / stepY;
        }
    }
    out.height += out.slopeX * (x - insideX) + out.slopeY * (y - insideY);
    return out;
}

Vec3 HeightSurface::PointAt(double x, double y) const {
    const Vec3 across = Across(place);
    const double h = At(x, y).height;
    const auto& [o, n, a] = place;
    return {o.x + x * a.x + y * across.x + h * n.x, o.y + x * a.y + y * across.y + h * n.y, o.z + x * a.z + y * across.z + h * n.z};
}

Vec3 HeightSurface::InPlace(const Vec3& point) const {
    const Vec3 d{point.x - place.origin.x, point.y - place.origin.y, point.z - place.origin.z};
    return {DotOf(d, place.xDir), DotOf(d, Across(place)), DotOf(d, place.normal)};
}

Result<Shape> MakeFreeSurface(const FreeSurface& freeform) {
    using Out = Result<Shape>;
    const auto& s = freeform.surface;
    if (s.piecesX < 1 || s.piecesY < 1 || s.heights.size() != static_cast<std::size_t>((s.piecesX + 3) * (s.piecesY + 3)) || freeform.outlines.empty()) {
        return Out::Failure(kFailure);
    }
    return Guarded(kFailure, [&]() -> Out {
        const auto spline = SplineOf(s);
        const double highX = s.fromX + s.piecesX * s.stepX, highY = s.fromY + s.piecesY * s.stepY;
        const double tolerance = 2.0e-4 * std::max(highX - s.fromX, highY - s.fromY);
        BRepBuilderAPI_MakeFace maker;
        bool isFirst = true;
        for (const auto& outline : freeform.outlines) {
            BRepBuilderAPI_MakeWire wire;
            for (const auto& part : outline) {
                std::vector<Vec2> points;
                for (const auto& p : part.points) {
                    const Vec2 in{std::clamp(p.u, s.fromX, highX), std::clamp(p.v, s.fromY, highY)};
                    if (points.empty() || std::hypot(in.u - points.back().u, in.v - points.back().v) > 1.0e-6) {
                        points.push_back(in);
                    }
                }
                if (points.size() < 2) {
                    continue;
                }
                const auto line = LineThrough(points, tolerance);
                if (line.IsNull()) {
                    return Out::Failure(kFailure);
                }
                BRepBuilderAPI_MakeEdge edge(line, spline);
                if (!edge.IsDone()) {
                    return Out::Failure(kFailure);
                }
                TopoDS_Edge made = edge.Edge();
                BRepLib::BuildCurve3d(made, 1.0e-5);
                wire.Add(made);
                if (!wire.IsDone()) {
                    return Out::Failure(kFailure);
                }
            }
            if (isFirst) {
                maker = BRepBuilderAPI_MakeFace(spline, wire.Wire(), true);
            } else {
                maker.Add(wire.Wire());
            }
            isFirst = false;
        }
        if (!maker.IsDone()) {
            return Out::Failure(kFailure);
        }
        TopoDS_Face face = maker.Face();
        BRepLib::BuildCurves3d(face);
        BRepLib::SameParameter(face, 1.0e-6, true);
        ShapeFix_Face fix(face);
        fix.Perform();
        fix.FixOrientation();
        face = fix.Face();
        const auto usable = [](const TopoDS_Shape& shape) { return !shape.IsNull() && BRepCheck_Analyzer(shape).IsValid(); };
        if (!usable(face)) {
            ShapeFix_Shape more(face);
            more.Perform();
            const auto faces = SubShapes(more.Shape(), TopAbs_FACE);
            if (faces.Extent() != 1 || !usable(faces(1))) {
                return Out::Failure(kFailure);
            }
            face = TopoDS::Face(faces(1));
        }
        return Out::Success(WrapShape(face));
    });
}

struct NearestOnFace::Parts {
    TopoDS_Face face;
    occ::handle<ShapeAnalysis_Surface> surface;
    std::unique_ptr<BRepTopAdaptor_FClass2d> inside;
    bool isSpline = false;
    std::optional<gp_Pnt2d> last; // Places are often asked for one after the other along a line.

    [[nodiscard]] gp_Pnt2d Nearest(const gp_Pnt& from) {
        if (isSpline && last) {
            if (const auto at = Follow(from, *last)) {
                return *(last = at);
            }
        }
        return *(last = surface->ValueOfUV(from, Precision::Confusion()));
    }

private:
    /// Newton's method from a place nearby. A search over the whole surface takes a hundred times longer.
    [[nodiscard]] std::optional<gp_Pnt2d> Follow(const gp_Pnt& from, gp_Pnt2d at) const {
        double lowU = 0.0, highU = 0.0, lowV = 0.0, highV = 0.0;
        const auto& s = surface->Surface();
        s->Bounds(lowU, highU, lowV, highV);
        for (int pass = 0; pass < 12; ++pass) {
            gp_Pnt p;
            gp_Vec u, v, uu, vv, uv;
            s->D2(at.X(), at.Y(), p, u, v, uu, vv, uv);
            const gp_Vec away(from, p);
            const double a = u.SquareMagnitude() + away.Dot(uu), b = u.Dot(v) + away.Dot(uv), c = v.SquareMagnitude() + away.Dot(vv);
            const double determinant = a * c - b * b, right = -away.Dot(u), up = -away.Dot(v);
            if (!(a > 0.0) || !(determinant > 1.0e-9 * a * a)) {
                return std::nullopt;
            }
            const double du = (right * c - up * b) / determinant, dv = (up * a - right * b) / determinant;
            at.SetCoord(at.X() + du, at.Y() + dv);
            if (at.X() < lowU || at.X() > highU || at.Y() < lowV || at.Y() > highV) {
                return std::nullopt;
            }
            if (u.Magnitude() * std::abs(du) + v.Magnitude() * std::abs(dv) < 1.0e-9) {
                return at;
            }
        }
        return std::nullopt;
    }
};

NearestOnFace::NearestOnFace(const Shape& face) : parts_(std::make_shared<Parts>()) {
    const auto faces = SubShapes(UnwrapShape(face), TopAbs_FACE);
    if (faces.Extent() > 0) {
        parts_->face = TopoDS::Face(faces(1));
        parts_->surface = new ShapeAnalysis_Surface(BRep_Tool::Surface(parts_->face));
        parts_->isSpline = parts_->surface->Surface()->IsKind(STANDARD_TYPE(Geom_BSplineSurface));
        parts_->inside = std::make_unique<BRepTopAdaptor_FClass2d>(parts_->face, Precision::PConfusion());
    }
}

bool NearestOnFace::Find(const Vec3& place, Foot& foot) const {
    if (!parts_->surface) {
        return false;
    }
    try {
        const gp_Pnt from = ToPoint(place);
        const gp_Pnt2d at = parts_->Nearest(from);
        gp_Pnt p;
        gp_Vec u, v;
        parts_->surface->Surface()->D1(at.X(), at.Y(), p, u, v);
        const gp_Vec normal = u.Crossed(v);
        if (normal.Magnitude() < 1.0e-12) {
            return false;
        }
        foot.point = {p.X(), p.Y(), p.Z()};
        foot.normal = {normal.X() / normal.Magnitude(), normal.Y() / normal.Magnitude(), normal.Z() / normal.Magnitude()};
        foot.distance = p.Distance(from);
        foot.isInside = parts_->inside->Perform(at) != TopAbs_OUT;
        return true;
    } catch (const Standard_Failure&) {
        return false;
    }
}

} // namespace spark3d::kernel
