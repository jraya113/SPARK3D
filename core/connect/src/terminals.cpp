#include "terminals.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::connect {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr const char* kWrongFace = "Select flat faces or the outside of round ones";

Vec3 From(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }

std::optional<TopoDS_Face> FaceOf(const FaceToConnect& face) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(kernel::OcctShape(face.body), TopAbs_FACE, faces);
    if (face.face < 0 || face.face >= faces.Extent()) {
        return std::nullopt;
    }
    return TopoDS::Face(faces.FindKey(face.face + 1));
}

struct RoundPart {
    Vec3 middle{};
    Vec3 axis{};
    double radius = 0.0;
    double height = 0.0;
};
std::optional<RoundPart> RoundPartOf(const TopoDS_Face& face) {
    const BRepAdaptor_Surface surface(face);
    if (surface.GetType() != GeomAbs_Cylinder) {
        return std::nullopt;
    }
    const gp_Cylinder cylinder = surface.Cylinder();
    // A bore has its normal towards the axis.
    const bool outwards = cylinder.Direct() == (face.Orientation() != TopAbs_REVERSED);
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    if (!outwards || u1 - u0 < kPi) {
        return std::nullopt;
    }
    const Vec3 axis = From(cylinder.Axis().Direction().XYZ());
    return RoundPart{From(cylinder.Location().XYZ()) + axis * (0.5 * (v0 + v1)), axis, cylinder.Radius(), v1 - v0};
}

/// How far the outline is away in each direction, from inside of it. The nearest crossing counts, so the
/// result stays within an outline with hollows. Empty when the middle lies outside.
std::vector<double> Measure(const std::vector<Vec2>& outline, const Vec2& middle, double turn, int directions) {
    std::vector<double> out;
    for (int i = 0; i < directions; ++i) {
        const double angle = turn + 2.0 * kPi * i / directions, c = std::cos(angle), s = std::sin(angle);
        double nearest = 1.0e100;
        int crossings = 0;
        for (std::size_t k = 0; k < outline.size(); ++k) {
            const Vec2 &a = outline[k], &b = outline[(k + 1) % outline.size()];
            // Heights over the ray and lengths along it
            const double ha = (a.v - middle.v) * c - (a.u - middle.u) * s, hb = (b.v - middle.v) * c - (b.u - middle.u) * s;
            if ((ha > 0.0) == (hb > 0.0)) {
                continue;
            }
            const double t = ha / (ha - hb);
            const double along = (a.u + (b.u - a.u) * t - middle.u) * c + (a.v + (b.v - a.v) * t - middle.v) * s;
            if (along > 0.0) {
                nearest = std::min(nearest, along);
                ++crossings;
            }
        }
        if (crossings % 2 == 0) {
            return {};
        }
        out.push_back(nearest);
    }
    return out;
}

/// The feet stay a little within the faces, so that they never hang over an edge.
constexpr double kWithin = 0.97;

void SetOutline(Terminal& t, const std::vector<Vec2>& outline, const Vec2& middle, double turn) {
    const Vec3 yDir = Cross(t.out, t.xDir);
    const auto place = [&](double radius, double angle) {
        return t.center + t.xDir * (radius * std::cos(angle)) + yDir * (radius * std::sin(angle));
    };
    const auto distant = Measure(outline, middle, turn, kDirections);
    for (int i = 0; i < kDirections; ++i) {
        t.outline.push_back(place(distant[static_cast<std::size_t>(i)] * kWithin, turn + 2.0 * kPi * i / kDirections));
    }
}

} // namespace

kernel::Result<Vec3> MiddleOf(const FaceToConnect& which) {
    using Out = kernel::Result<Vec3>;
    const auto face = FaceOf(which);
    if (!face) {
        return Out::Failure(kWrongFace);
    }
    if (const auto round = RoundPartOf(*face)) {
        return Out::Success(round->middle);
    }
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(*face, properties);
    return Out::Success(From(properties.CentreOfMass().XYZ()));
}

kernel::Result<Terminal> MakeTerminal(const FaceToConnect& which, const Vec3& towards) {
    using Out = kernel::Result<Terminal>;
    const auto face = FaceOf(which);
    if (!face) {
        return Out::Failure(kWrongFace);
    }
    Terminal t;
    if (const auto round = RoundPartOf(*face)) {
        t.center = round->middle;
        t.xDir = round->axis;
        t.out = Unit(Across(towards - round->middle, round->axis));
        if (Length(t.out) < 0.5) {
            t.out = AnyAcross(round->axis);
        }
        const double halfHeight = 0.45 * round->height, halfWidth = 0.75 * round->radius;
        const std::vector<Vec2> outline{{-halfHeight, -halfWidth}, {halfHeight, -halfWidth}, {halfHeight, halfWidth}, {-halfHeight, halfWidth}};
        SetOutline(t, outline, {}, 0.0);
        const Vec3 yDir = Cross(t.out, t.xDir);
        for (std::size_t i = 0; i < 4; ++i) {
            t.corners[i] = t.center + t.xDir * outline[i].u + yDir * outline[i].v;
        }
        t.border.assign(t.corners.begin(), t.corners.end());
        t.sharp = t.border;
        t.isRectangle = true;
        t.reach = std::sqrt(4.0 * halfHeight * halfWidth / kPi);
        t.depth = round->radius;
        t.height = round->height;
        return Out::Success(t);
    }

    const BRepAdaptor_Surface surface(*face);
    if (surface.GetType() != GeomAbs_Plane) {
        return Out::Failure(kWrongFace);
    }
    const gp_Pln plane = surface.Plane();
    t.out = From(plane.Axis().Direction().XYZ());
    if ((face->Orientation() == TopAbs_REVERSED) == plane.Direct()) {
        t.out = t.out * -1.0;
    }
    // The longest straight side sets the directions, so that a rectangle keeps its corners.
    std::vector<Vec3> border;
    double longest = 0.0;
    t.xDir = From(plane.XAxis().Direction().XYZ());
    int sides = 0;
    bool straight = true;
    for (BRepTools_WireExplorer it(BRepTools::OuterWire(*face), *face); it.More(); it.Next()) {
        const BRepAdaptor_Curve curve(it.Current());
        const bool forward = it.Current().Orientation() != TopAbs_REVERSED;
        const bool isLine = curve.GetType() == GeomAbs_Line;
        const int steps = isLine ? 1 : 48;
        for (int i = 0; i < steps; ++i) {
            const double part = static_cast<double>(forward ? i : steps - i) / steps;
            border.push_back(From(curve.Value(curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * part).XYZ()));
        }
        ++sides;
        straight = straight && isLine;
        if (isLine) {
            const Vec3 side = From(curve.Value(curve.LastParameter()).XYZ()) - From(curve.Value(curve.FirstParameter()).XYZ());
            if (Length(side) > longest + 1.0e-7) {
                longest = Length(side);
                t.xDir = Unit(side);
            }
        }
    }
    if (border.size() < 3) {
        return Out::Failure(kWrongFace);
    }
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(*face, properties);
    t.center = From(properties.CentreOfMass().XYZ());
    const Vec3 yDir = Cross(t.out, t.xDir);
    std::vector<Vec2> outline;
    double area = 0.0;
    for (const auto& p : border) {
        outline.push_back({Dot(p - t.center, t.xDir), Dot(p - t.center, yDir)});
    }
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2 &a = outline[i], &b = outline[(i + 1) % outline.size()];
        area += 0.5 * (a.u * b.v - a.v * b.u);
    }
    if (area < 0.0) {
        std::reverse(outline.begin(), outline.end());
    }
    // One of the measured directions points at the first corner of a rectangle.
    double turn = 0.0;
    bool isRectangle = straight && sides == 4 && outline.size() == 4;
    for (std::size_t i = 0; isRectangle && i < 4; ++i) {
        const Vec2 &a = outline[i], &b = outline[(i + 1) % 4], &c = outline[(i + 2) % 4];
        const double along = (b.u - a.u) * (c.u - b.u) + (b.v - a.v) * (c.v - b.v);
        isRectangle = std::abs(along) < 1.0e-6 * std::hypot(b.u - a.u, b.v - a.v) * std::hypot(c.u - b.u, c.v - b.v);
    }
    if (isRectangle) {
        turn = std::atan2(outline[0].v, outline[0].u);
    }
    if (Measure(outline, {}, turn, kDirections).empty()) {
        return Out::Failure("The middle of a face lies outside of it. Divide the face with Split Face first");
    }
    SetOutline(t, outline, {}, turn);
    for (const auto& p : outline) {
        t.border.push_back(t.center + (t.xDir * p.u + yDir * p.v) * kWithin);
    }
    if (straight) {
        t.sharp = t.border;
    }
    t.isRectangle = isRectangle;
    if (isRectangle) {
        for (std::size_t i = 0; i < 4; ++i) {
            t.corners[i] = t.center + (t.xDir * outline[i].u + yDir * outline[i].v) * kWithin;
        }
    } else {
        const auto distant = Measure(outline, {}, 0.25 * kPi, 4);
        const double most = *std::min_element(distant.begin(), distant.end()) * kWithin;
        for (std::size_t i = 0; i < 4; ++i) {
            const double angle = kPi * (0.25 + 0.5 * static_cast<double>(i));
            t.corners[i] = t.center + t.xDir * (most * std::cos(angle)) + yDir * (most * std::sin(angle));
        }
    }
    t.reach = std::sqrt(std::abs(area) / kPi);
    return Out::Success(t);
}

} // namespace spark3d::connect
