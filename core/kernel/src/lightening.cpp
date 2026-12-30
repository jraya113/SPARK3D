#include "spark3d/kernel/print_features.hpp"

#include "print_shapes.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <GeomAbs_JoinType.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::kernel {

namespace {

using print::Place;
using Change = Result<BodyChange>;

double AreaOf(const TopoDS_Shape& faces) {
    GProp_GProps sums;
    BRepGProp::SurfaceProperties(faces, sums);
    return std::abs(sums.Mass());
}

/// A flat face without holes, moved inwards or outwards. Parts of it can come loose or vanish.
std::vector<TopoDS_Face> Offset(const TopoDS_Face& face, double distance) {
    std::vector<TopoDS_Face> out;
    BRepOffsetAPI_MakeOffset offset(face, GeomAbs_Arc);
    offset.Perform(distance);
    if (!offset.IsDone() || offset.Shape().IsNull()) {
        return out;
    }
    const ShapeMap wires = SubShapes(offset.Shape(), TopAbs_WIRE);
    for (int i = 1; i <= wires.Extent(); ++i) {
        const BRepBuilderAPI_MakeFace made(TopoDS::Wire(wires.FindKey(i)), true);
        if (made.IsDone()) {
            out.push_back(made.Face());
        }
    }
    return out;
}

TopoDS_Compound Group(const std::vector<TopoDS_Face>& faces) {
    TopoDS_Compound group;
    const BRep_Builder builder;
    builder.MakeCompound(group);
    for (const auto& face : faces) {
        builder.Add(group, face);
    }
    return group;
}

/// The part of the face that lies `margin` away from its border and its holes. Null when there is none.
TopoDS_Shape RegionOf(const TopoDS_Face& face, double margin) {
    const TopoDS_Wire outer = BRepTools::OuterWire(face);
    const auto inside = Offset(BRepBuilderAPI_MakeFace(outer, true).Face(), -margin);
    if (inside.empty()) {
        return {};
    }
    TopoDS_Shape region = Group(inside);
    std::vector<TopoDS_Face> holes;
    const ShapeMap wires = SubShapes(face, TopAbs_WIRE);
    for (int i = 1; i <= wires.Extent(); ++i) {
        if (!wires.FindKey(i).IsSame(outer)) {
            const auto grown = Offset(BRepBuilderAPI_MakeFace(TopoDS::Wire(wires.FindKey(i)), true).Face(), margin);
            holes.insert(holes.end(), grown.begin(), grown.end());
        }
    }
    for (const auto& hole : holes) { // One by one, because those of close holes overlap.
        BRepAlgoAPI_Cut cut(region, hole);
        if (!cut.IsDone()) {
            return {};
        }
        region = cut.Shape();
    }
    return region;
}

/// The windows of a layout: one or two outlines around the origin, and where they go.
struct Layout {
    std::vector<std::vector<Vec2>> outlines;
    struct Spot {
        Vec2 at;
        std::size_t outline;
    };
    std::vector<Spot> spots;
    double reach = 0.0; // From the middle of a window to its corners
};

std::vector<Vec2> Regular(int corners, double reach, double firstDegrees) {
    std::vector<Vec2> out;
    for (int i = 0; i < corners; ++i) {
        const double angle = firstDegrees * std::numbers::pi / 180.0 + 2.0 * std::numbers::pi * i / corners;
        out.push_back({reach * std::cos(angle), reach * std::sin(angle)});
    }
    return out;
}

/// Covers a rectangle of this size around `middle`. No spots when there would be too many.
Layout LayoutOf(const LighteningSpec& spec, const Vec2& middle, double width, double height) {
    using std::numbers::sqrt3;
    Layout out;
    double du = spec.cell + spec.web, dv = du;
    if (spec.shape == WindowShape::Square) {
        out.reach = spec.cell * std::numbers::sqrt2 / 2.0;
        out.outlines = {Regular(4, out.reach, 45.0)};
    } else if (spec.shape == WindowShape::Hexagon) {
        out.reach = spec.cell / sqrt3;
        out.outlines = {Regular(6, out.reach, 30.0)};
        dv = du * sqrt3 / 2.0;
    } else {
        out.reach = spec.cell / sqrt3;
        out.outlines = {Regular(3, out.reach, 90.0), Regular(3, out.reach, 30.0)};
        // Triangles that lie side by side have this size when each one keeps half of the webs.
        const double side = spec.cell + sqrt3 * spec.web;
        du = side / 2.0;
        dv = side * sqrt3 / 2.0;
    }
    const double across = std::ceil(0.5 * width / du) + 1.0, up = std::ceil(0.5 * height / dv) + 1.0;
    if (!((2.0 * across + 1.0) * (2.0 * up + 1.0) <= 4.0 * kMostWindows)) {
        return out;
    }
    const int columns = static_cast<int>(across), rows = static_cast<int>(up);
    for (int j = -rows; j <= rows; ++j) {
        for (int i = -columns; i <= columns; ++i) {
            const bool odd = (j & 1) != 0;
            Vec2 at{middle.u + i * du, middle.v + j * dv};
            std::size_t outline = 0;
            if (spec.shape == WindowShape::Hexagon && odd) {
                at.u += 0.5 * du;
            } else if (spec.shape == WindowShape::Triangle) {
                outline = ((i + j) & 1) != 0 ? 1 : 0;
                at.v += dv * (outline == 0 ? -1.0 : 1.0) / 6.0;
            }
            out.spots.push_back({at, outline});
        }
    }
    return out;
}

/// The outline with round corners.
TopoDS_Face Rounded(const std::vector<Vec2>& corners, const Place& place, double radius) {
    if (radius <= 0.0) {
        BRepBuilderAPI_MakePolygon outline;
        for (const auto& c : corners) {
            outline.Add(place.Point(c.u, c.v));
        }
        outline.Close();
        return BRepBuilderAPI_MakeFace(outline.Wire(), true).Face();
    }
    const std::size_t n = corners.size();
    const double half = std::numbers::pi / 2.0 - std::numbers::pi / static_cast<double>(n); // Of the angle at a corner
    const double reach = std::hypot(corners[0].u, corners[0].v);
    const double back = radius / std::tan(half) / (2.0 * reach * std::cos(half)); // As a share of a side
    const double middle = (reach - radius / std::sin(half) + radius) / reach;     // Of the arc, as a share of the reach
    BRepBuilderAPI_MakeWire wire;
    const auto between = [&](std::size_t from, std::size_t to, double share) {
        const Vec2 &a = corners[from % n], &b = corners[to % n];
        return place.Point(a.u + (b.u - a.u) * share, a.v + (b.v - a.v) * share);
    };
    for (std::size_t i = 0; i < n; ++i) {
        const gp_Pnt end = between(i, i + 1, 1.0 - back);
        if (back < 0.5 - 1.0e-6) {
            wire.Add(BRepBuilderAPI_MakeEdge(between(i, i + 1, back), end).Edge());
        }
        const Vec2& corner = corners[(i + 1) % n];
        const gp_Pnt top = place.Point(corner.u * middle, corner.v * middle);
        wire.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(end, top, between(i + 1, i + 2, back)).Value()).Edge());
    }
    return BRepBuilderAPI_MakeFace(wire.Wire(), true).Face();
}

/// Rounds the corners that point outwards. What is narrower than two radii goes away.
std::vector<TopoDS_Face> RoundCorners(const TopoDS_Face& face, double radius) {
    if (radius <= 0.0) {
        return {face};
    }
    std::vector<TopoDS_Face> out;
    for (const auto& core : Offset(face, -radius)) {
        for (const auto& grown : Offset(core, radius)) {
            out.push_back(grown);
        }
    }
    return out;
}

/// The frame of a flat face. X runs along its longest straight edge.
Place FrameOf(const TopoDS_Face& face, const gp_Pln& plane) {
    gp_Dir x = plane.XAxis().Direction();
    double longest = 0.0;
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges.FindKey(i)));
        const double length = curve.LastParameter() - curve.FirstParameter();
        if (curve.GetType() == GeomAbs_Line && length > longest + kNear) {
            longest = length;
            x = curve.Line().Direction();
        }
    }
    gp_Dir out = plane.Axis().Direction();
    if ((face.Orientation() == TopAbs_REVERSED) == plane.Direct()) {
        out.Reverse();
    }
    return {plane.Location(), x, out};
}

std::string ProblemOf(const LighteningSpec& spec) {
    if (spec.web < kLeastPrintedWall || spec.margin < kLeastPrintedWall) {
        return "Webs and margins under 0.8 mm are too thin to print";
    }
    if (!(spec.cell > 0.0) || spec.corner < 0.0 || spec.depth < 0.0) {
        return "Enter sizes above 0";
    }
    // The circle that fits into a window
    const double inside = spec.shape == WindowShape::Triangle ? spec.cell / (2.0 * std::numbers::sqrt3) : 0.5 * spec.cell;
    return spec.corner >= inside - kNear ? "The radius is too large for these windows" : "";
}

} // namespace

Result<BodyChange> MakeLightening(const Shape& body, const LighteningSpec& spec) {
    if (const auto problem = ProblemOf(spec); !problem.empty()) {
        return Change::Failure(problem);
    }
    return Guarded("The windows do not fit this face", [&]() {
        const ShapeMap faces = SubShapes(UnwrapShape(body), TopAbs_FACE);
        const auto plane = spec.face >= 0 && spec.face < faces.Extent() ? PlaneOf(faces.FindKey(spec.face + 1)) : std::nullopt;
        if (!plane) {
            return Change::Failure("Select a flat face");
        }
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(spec.face + 1));
        const Place frame = FrameOf(face, *plane);
        const print::FlatBorder border(face, frame);
        const Vec2 low = border.Min(), high = border.Max();
        const auto layout = LayoutOf(spec, {0.5 * (low.u + high.u), 0.5 * (low.v + high.v)}, high.u - low.u, high.v - low.v);
        if (layout.spots.empty()) {
            return Change::Failure("There would be too many windows. Make them larger");
        }
        const TopoDS_Shape region = RegionOf(face, spec.margin);
        const Vec3 inwards{-frame.z.X(), -frame.z.Y(), -frame.z.Z()};
        const Vec3 start{frame.at.X(), frame.at.Y(), frame.at.Z()};
        const double depth = spec.depth > 0.0 ? spec.depth : ReachAlong(body, start, inwards) + 1.0;
        const gp_Vec path = ToVector(inwards) * depth;
        std::vector<TopoDS_Face> whole, plain;
        for (const auto& outline : layout.outlines) {
            whole.push_back(Rounded(outline, frame, spec.corner));
            plain.push_back(Rounded(outline, frame, 0.0));
        }
        const double least = 0.15 * spec.cell * spec.cell;
        std::vector<TopoDS_Shape> tools;
        const auto add = [&](const TopoDS_Shape& window) {
            TopoDS_Shape solid = BRepPrimAPI_MakePrism(window, path).Shape();
            OrientSolid(solid);
            tools.push_back(solid);
        };
        for (const auto& spot : layout.spots) {
            const bool inside = border.Contains(spot.at);
            const double free = border.DistanceTo(spot.at) - spec.margin;
            if (!inside && free > layout.reach) {
                continue;
            }
            gp_Trsf move;
            move.SetTranslation(frame.Vector(spot.at.u, spot.at.v, 0.0));
            const TopLoc_Location there(move);
            if (inside && free >= layout.reach) {
                add(whole[spot.outline].Moved(there));
                continue;
            }
            if (region.IsNull()) {
                continue;
            }
            const TopoDS_Shape window = plain[spot.outline].Moved(there);
            BRepAlgoAPI_Common common(window, region);
            if (!common.IsDone()) {
                continue;
            }
            if (AreaOf(common.Shape()) > AreaOf(window) * (1.0 - 1.0e-6)) {
                add(whole[spot.outline].Moved(there));
                continue;
            }
            const ShapeMap pieces = SubShapes(common.Shape(), TopAbs_FACE);
            for (int i = 1; i <= pieces.Extent(); ++i) {
                for (const auto& rounded : RoundCorners(TopoDS::Face(pieces.FindKey(i)), spec.corner)) {
                    if (AreaOf(rounded) >= least) {
                        add(rounded);
                    }
                }
            }
        }
        if (tools.empty()) {
            return Change::Failure("No window fits between the borders of this face. Make the windows smaller");
        }
        const auto cut = print::Together(tools);
        return cut ? Change::Success({{}, cut.value, 0.0}) : Change::Failure(cut.error);
    });
}

Result<BodyChange> MakeBoltPockets(const BoltPocketSpec& spec) {
    if (spec.axes.empty()) {
        return Change::Failure("Choose at least one place");
    }
    if (std::min({spec.bolt, spec.head, spec.headHeight}) <= 0.0 || spec.open < 0.0 || spec.clearance < 0.0) {
        return Change::Failure("Enter sizes above 0");
    }
    if (spec.depth < kLeastPrintedWall) {
        return Change::Failure("The wall over the head must be at least 0.8 mm thick");
    }
    if (spec.head <= spec.bolt) {
        return Change::Failure("The head must be wider than the bolt");
    }
    return Guarded("The pocket could not be made", [&]() {
        const double c = spec.clearance, half = 0.5 * spec.head + c;
        std::vector<TopoDS_Shape> tools;
        for (const auto& axis : spec.axes) {
            const Place place = print::PlaceOf(axis, spec.side);
            tools.push_back(print::Rod(place, 0.5 * spec.bolt + c, {0.0, spec.depth + c}));
            tools.push_back(print::Block(place, {-half, half + spec.open}, {-half, half}, {spec.depth, spec.depth + spec.headHeight + 2.0 * c}));
        }
        const auto cut = print::United(tools);
        return cut ? Change::Success({{}, cut.value, 0.0}) : Change::Failure(cut.error);
    });
}

} // namespace spark3d::kernel
