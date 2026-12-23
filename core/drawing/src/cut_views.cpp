#include "cut_views.hpp"

#include "vec.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <Bnd_Box.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Ax3.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace spark3d::drawing::detail {

namespace {

gp_Pnt Point(const Vec3& v) { return {v.x, v.y, v.z}; }
gp_Dir Direction(const Vec3& v) { return {v.x, v.y, v.z}; }
Vec3 From(const gp_XYZ& p) { return {p.X(), p.Y(), p.Z()}; }

struct Span {
    double back = std::numeric_limits<double>::max();
    double front = std::numeric_limits<double>::lowest();
};

/// How far the shapes reach along the direction to the viewer.
Span SpanOf(const std::vector<TopoDS_Shape>& shapes, const Frame& frame) {
    gp_Trsf upright;
    upright.SetTransformation(gp_Ax3(gp_Pnt(0.0, 0.0, 0.0), Direction(Cross(frame.right, frame.up)), Direction(frame.right)));
    Span out;
    for (const auto& shape : shapes) {
        if (shape.IsNull()) {
            continue;
        }
        Bnd_Box box;
        BRepBndLib::AddOptimal(shape.Moved(TopLoc_Location(upright)), box, false, false);
        if (!box.IsVoid()) {
            out.back = std::min(out.back, box.CornerMin().Z());
            out.front = std::max(out.front, box.CornerMax().Z());
        }
    }
    return out;
}

/// Where the axis of the nearest hole lies whose axis is seen from the side inside the outline. When there
/// is no hole, a shaft will do.
std::optional<double> NearestAxis(const std::vector<TopoDS_Shape>& shapes, const std::vector<Vec2>& outline, const Frame& frame) {
    const Vec3 toward = Cross(frame.right, frame.up);
    std::optional<double> hole;
    std::optional<double> shaft;
    for (const auto& shape : shapes) {
        if (shape.IsNull()) {
            continue;
        }
        NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
        TopExp::MapShapes(shape, TopAbs_FACE, faces);
        for (int i = 1; i <= faces.Extent(); ++i) {
            const TopoDS_Face& face = TopoDS::Face(faces.FindKey(i));
            const BRepAdaptor_Surface surface(face);
            // A fillet covers a quarter turn, a hole at least half of one.
            if (surface.GetType() != GeomAbs_Cylinder || surface.LastUParameter() - surface.FirstUParameter() < kPi - 1.0e-6) {
                continue;
            }
            const gp_Cylinder cylinder = surface.Cylinder();
            const Vec3 along = From(cylinder.Axis().Direction().XYZ());
            if (std::abs(Dot(along, toward)) > 1.0e-6) {
                continue;
            }
            const Vec3 origin = From(cylinder.Axis().Location().XYZ());
            bool isInside = false;
            constexpr int kSteps = 16;
            for (int step = 0; step <= kSteps && !isInside; ++step) {
                const double v = surface.FirstVParameter() + step * (surface.LastVParameter() - surface.FirstVParameter()) / kSteps;
                const Vec3 at = Add(origin, Mul(along, v));
                isInside = IsInside(outline, {Dot(frame.right, at), Dot(frame.up, at)});
            }
            if (!isInside) {
                continue;
            }
            const bool isHole = (face.Orientation() == TopAbs_REVERSED) == cylinder.Position().Direct();
            auto& nearest = isHole ? hole : shaft;
            nearest = std::max(nearest.value_or(std::numeric_limits<double>::lowest()), Dot(toward, origin));
        }
    }
    return hole ? hole : shaft;
}

} // namespace

Opened BrokenOut(std::vector<TopoDS_Shape> shapes, const std::vector<BreakOut>& breakOuts, const Frame& frame) {
    Opened out;
    out.cuts.resize(shapes.size());
    const Vec3 toward = Cross(frame.right, frame.up);
    const Span span = SpanOf(shapes, frame);
    const auto whole = shapes;
    for (const auto& breakOut : breakOuts) {
        const auto outline = OutlineOf(breakOut);
        if (outline.size() < 3 || span.front <= span.back) {
            out.depths.push_back(0.0);
            out.levels.emplace_back();
            continue;
        }
        const double level = breakOut.depth ? span.front - *breakOut.depth
                                            : NearestAxis(whole, outline, frame).value_or(0.5 * (span.front + span.back));
        out.depths.push_back(span.front - level);
        const bool isOpen = level < span.front - 1.0e-6;
        out.levels.push_back(isOpen ? std::optional(level) : std::nullopt);
        if (!isOpen) {
            continue;
        }
        BRepBuilderAPI_MakePolygon polygon;
        for (const auto& p : outline) {
            polygon.Add(Point(Add(Add(Mul(frame.right, p.u), Mul(frame.up, p.v)), Mul(toward, level))));
        }
        polygon.Close();
        BRepBuilderAPI_MakeFace bottom(polygon.Wire(), true);
        if (!bottom.IsDone()) {
            throw Standard_Failure("the outline of the break-out is not usable");
        }
        const Vec3 way = Mul(toward, span.front - level + 1.0);
        BRepPrimAPI_MakePrism prism(bottom.Face(), gp_Vec(way.x, way.y, way.z));
        const TopoDS_Shape floor = prism.FirstShape();
        for (std::size_t i = 0; i < shapes.size(); ++i) {
            if (shapes[i].IsNull()) {
                continue;
            }
            BRepAlgoAPI_Cut cut(shapes[i], prism.Shape());
            if (!cut.IsDone() || cut.HasErrors()) {
                throw Standard_Failure("the model could not be opened here");
            }
            // The cut faces of earlier break-outs may be smaller now, or gone.
            std::vector<TopoDS_Shape> faces;
            const auto follow = [&](const TopoDS_Shape& face) {
                const auto& pieces = cut.Modified(face);
                for (const auto& piece : pieces) {
                    faces.push_back(piece);
                }
                if (pieces.IsEmpty() && !cut.IsDeleted(face)) {
                    faces.push_back(face);
                }
            };
            for (const auto& face : out.cuts[i]) {
                follow(face);
            }
            follow(floor);
            shapes[i] = cut.Shape();
            NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> left;
            TopExp::MapShapes(shapes[i], TopAbs_FACE, left);
            std::erase_if(faces, [&](const TopoDS_Shape& face) { return !left.Contains(face); });
            out.cuts[i] = std::move(faces);
            if (left.IsEmpty()) {
                shapes[i].Nullify();
            }
        }
    }
    out.shapes = std::move(shapes);
    return out;
}

std::vector<TopoDS_Shape> Sliced(const TopoDS_Shape& shape, const SlicePlane& plane) {
    Bnd_Box bounds;
    BRepBndLib::Add(shape, bounds);
    if (bounds.IsVoid()) {
        return {};
    }
    const gp_Pnt low = bounds.CornerMin();
    const gp_Pnt high = bounds.CornerMax();
    const Vec3 middle = Mul(Add(From(low.XYZ()), From(high.XYZ())), 0.5);
    const double reach = 1.0 + low.Distance(high);
    const double away = Dot(plane.normal, Add(plane.at, Mul(middle, -1.0)));
    if (std::abs(away) > reach) {
        return {};
    }
    const gp_Pln at(Point(Add(middle, Mul(plane.normal, away))), Direction(plane.normal));
    BRepAlgoAPI_Common common(shape, BRepBuilderAPI_MakeFace(at, -reach, reach, -reach, reach).Face());
    if (!common.IsDone() || common.HasErrors()) {
        throw Standard_Failure("the model could not be sliced here");
    }
    std::vector<TopoDS_Shape> out;
    for (TopExp_Explorer it(common.Shape(), TopAbs_FACE); it.More(); it.Next()) {
        out.push_back(it.Current());
    }
    return out;
}

void MarkOutlines(std::vector<DrawnCurve>& curves, const std::vector<BreakOut>& breakOuts, double slack) {
    const double reach = std::max(1.0e-3, slack);
    for (const auto& breakOut : breakOuts) {
        const auto outline = OutlineOf(breakOut);
        const auto isOn = [&](const Vec2& at) {
            for (std::size_t i = 0; i < outline.size(); ++i) {
                if (Distance(at, Closest(at, outline[i], outline[(i + 1) % outline.size()])) < reach) {
                    return true;
                }
            }
            return false;
        };
        for (auto& drawn : curves) {
            const auto& points = drawn.curve.points;
            bool isOutline = points.size() > 1;
            for (std::size_t i = 0; i + 1 < points.size() && isOutline; ++i) {
                isOutline = isOn(points[i]) && isOn(Middle(points[i], points[i + 1])) && isOn(points[i + 1]);
            }
            if (isOutline) {
                drawn.line = LineClass::BreakOut;
            }
        }
    }
}

} // namespace spark3d::drawing::detail
