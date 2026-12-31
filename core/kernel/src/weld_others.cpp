// Welds in holes, on edges, beside round bars, and between sheets that lie on each other.
#include "spark3d/kernel/weld_others.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "weld_sweep.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Builder.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace spark3d::kernel {

namespace {

using namespace weld;

const TopoDS_Face* FaceAt(const ShapeMap& faces, const WeldFaces& side) {
    return side.faces.empty() || side.faces.front() < 0 || side.faces.front() >= faces.Extent() ? nullptr : &TopoDS::Face(faces.FindKey(side.faces.front() + 1));
}

Shape Collected(const std::vector<TopoDS_Shape>& solids) {
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    std::for_each(solids.begin(), solids.end(), [&](const TopoDS_Shape& solid) { builder.Add(all, solid); });
    return WrapShape(all);
}

/// How far the faces of the hole go up from the plate.
double HeightOf(const Chain& ring, const gp_Pnt& on, const gp_Vec& up) {
    double most = 0.0;
    for (const auto& seam : ring.seams) {
        const ShapeMap edges = SubShapes(seam.first, TopAbs_EDGE);
        for (int i = 1; i <= edges.Extent(); ++i) {
            double from = 0.0;
            double to = 0.0;
            const Handle(Geom_Curve) curve = BRep_Tool::Curve(TopoDS::Edge(edges.FindKey(i)), from, to);
            if (!curve.IsNull()) {
                most = std::max(most, gp_Vec(on, curve->Value(0.5 * (from + to))).Dot(up));
            }
        }
    }
    return most;
}

Result<WeldBead> Plug(const WeldFaces& first, const WeldFaces& second, double depth, double mostGap) {
    using Out = Result<WeldBead>;
    FilletBead corner;
    corner.mostGap = mostGap;
    corner.allAround = true;
    const auto found = FindCorners(first, second, corner);
    if (!found) {
        return Out::Failure(found.error);
    }
    std::vector<TopoDS_Shape> solids;
    WeldBead out;
    for (const auto& ring : found.value.chains) {
        BRepBuilderAPI_MakeWire wire;
        for (const auto& seam : ring.seams) {
            wire.Add(BRepBuilderAPI_MakeEdge(seam.curve, std::min(seam.from, seam.to), std::max(seam.from, seam.to)).Edge());
        }
        if (!ring.isClosed || !wire.IsDone()) {
            return Out::Failure("Select the wall of a hole or a slot that ends on the other part");
        }
        const BRepBuilderAPI_MakeFace bottom(wire.Wire(), true);
        if (!bottom.IsDone()) {
            return Out::Failure("The part under the hole must be flat");
        }
        const Seam& seam = ring.seams.front();
        const gp_Pnt on = seam.curve->Value(seam.from);
        const auto up = NormalAt(seam.second, on);
        const double whole = up ? HeightOf(ring, on, *up) : 0.0;
        const double height = depth > 0.0 ? std::min(depth + seam.gap, whole) : whole;
        if (height < kTouch) {
            return Out::Failure("The hole has no depth");
        }
        const auto solid = Checked(BRepPrimAPI_MakePrism(bottom.Face(), *up * height).Shape(), "The hole could not be filled");
        if (!solid) {
            return Out::Failure(solid.error);
        }
        solids.push_back(UnwrapShape(solid.value));
        out.middle = MiddleOf(ring);
        Measure(ring, {}, 0.0, out);
    }
    out.isClosed = true;
    out.shape = Collected(solids);
    return Out::Success(std::move(out));
}

/// Across a butt joint: over to the second part and out of the material.
struct Top {
    gp_Pnt edge;
    gp_Vec over;
    gp_Vec up;
};
std::optional<Top> TopAt(const Seam& seam, double parameter) {
    const gp_Pnt at = seam.curve->Value(parameter);
    const auto up = NormalAt(seam.first, at);
    if (!up) {
        return std::nullopt;
    }
    gp_Vec over = seam.WayAt(parameter).Crossed(*up).Normalized();
    const double middle = 0.5 * (seam.from + seam.to);
    const gp_Pnt there = seam.curve->Value(middle);
    const auto upThere = NormalAt(seam.first, there);
    if (upThere && DistanceTo(seam.first, there.Translated(seam.WayAt(middle).Crossed(*upThere).Normalized() * 0.05)) < 0.025) {
        over.Reverse();
    }
    return Top{at, over, *up};
}

Result<WeldBead> Cap(const WeldFaces& first, const WeldFaces& second, const CapBead& bead) {
    using Out = Result<WeldBead>;
    const auto found = FindButts(first, second, bead.mostGap, bead.allAround);
    if (!found) {
        return Out::Failure(found.error);
    }
    WeldBead out;
    std::vector<TopoDS_Shape> solids;
    out.isClosed = std::all_of(found.value.chains.begin(), found.value.chains.end(), [](const Chain& chain) { return chain.isClosed; });
    for (const auto& chain : found.value.chains) {
        for (const auto& piece : PiecesOf(chain, bead.spans, false)) {
            const auto outlineAt = [&](const Seam& seam, double parameter) -> std::optional<Outline> {
                const auto top = TopAt(seam, parameter);
                if (!top) {
                    return std::nullopt;
                }
                const gp_Pnt middle = top->edge.Translated(top->over * (0.5 * seam.gap));
                return Outline{{middle.Translated(top->over * (-0.5 * bead.width)), middle.Translated(top->up * bead.height), middle.Translated(top->over * (0.5 * bead.width))}, {1}, {}};
            };
            const auto solid = Checked(Sweep(piece, outlineAt, WeldCorner::Miter), "The weld cannot follow these edges");
            if (!solid) {
                return Out::Failure(solid.error);
            }
            solids.push_back(UnwrapShape(solid.value));
            if (out.length == 0.0) {
                out.middle = MiddleOf(piece);
            }
            Measure(piece, {}, 0.0, out);
        }
    }
    out.shape = Collected(solids);
    return Out::Success(std::move(out));
}

/// A straight round edge or bar beside a flat face or another bar, seen along its axis.
struct Flare {
    gp_Ax1 axis; // Of the bar
    double radius = 0.0;
    double otherRadius = 0.0; // 0 for a flat face
    gp_Vec toOther;           // From the axis to where the two touch
    double from = 0.0;        // Where both are, along the axis
    double to = 0.0;
};

/// How far a face reaches along an axis.
std::pair<double, double> ReachOf(const TopoDS_Face& face, const gp_Ax1& axis) {
    std::pair out{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()};
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    for (int i = 1; i <= edges.Extent(); ++i) {
        double from = 0.0;
        double to = 0.0;
        const Handle(Geom_Curve) curve = BRep_Tool::Curve(TopoDS::Edge(edges.FindKey(i)), from, to);
        for (int k = 0; !curve.IsNull() && k <= 8; ++k) {
            const double at = gp_Vec(axis.Location(), curve->Value(std::lerp(from, to, k / 8.0))).Dot(axis.Direction());
            out = {std::min(out.first, at), std::max(out.second, at)};
        }
    }
    return out;
}

Result<Flare> FlareBetween(const TopoDS_Face& first, const TopoDS_Face& second, double mostGap) {
    using Out = Result<Flare>;
    BRepAdaptor_Surface one(first);
    BRepAdaptor_Surface two(second);
    const TopoDS_Face* bar = &first;
    const TopoDS_Face* other = &second;
    if (one.GetType() != GeomAbs_Cylinder) {
        std::swap(bar, other);
        std::swap(one, two);
    }
    if (one.GetType() != GeomAbs_Cylinder || (two.GetType() != GeomAbs_Cylinder && two.GetType() != GeomAbs_Plane)) {
        return Out::Failure("Select a round face and the flat or round face that it touches");
    }
    Flare out;
    out.axis = one.Cylinder().Axis();
    out.radius = one.Cylinder().Radius();
    const gp_Vec along(out.axis.Direction());
    double distance = 0.0;
    if (two.GetType() == GeomAbs_Plane) {
        const auto normal = NormalAt(*other, two.Plane().Location());
        if (!normal || std::abs(normal->Dot(along)) > 1.0e-4) {
            return Out::Failure("The bar must lie along the face");
        }
        out.toOther = normal->Reversed();
        distance = gp_Vec(out.axis.Location(), two.Plane().Location()).Dot(out.toOther) - out.radius;
    } else {
        out.otherRadius = two.Cylinder().Radius();
        const gp_Vec between(out.axis.Location(), two.Cylinder().Axis().Location());
        const gp_Vec across = between - along * between.Dot(along);
        if (!two.Cylinder().Axis().IsParallel(out.axis, 1.0e-4) || across.Magnitude() < out.radius) {
            return Out::Failure("The two bars must lie beside each other");
        }
        out.toOther = across.Normalized();
        distance = across.Magnitude() - out.radius - out.otherRadius;
    }
    if (std::abs(distance) > std::max(mostGap, kTouch)) {
        return Out::Failure("The parts do not touch");
    }
    const auto own = ReachOf(*bar, out.axis);
    const auto his = ReachOf(*other, out.axis);
    out.from = std::max(own.first, his.first);
    out.to = std::min(own.second, his.second);
    return out.to - out.from > kTouch ? Out::Success(std::move(out)) : Out::Failure("The parts do not touch");
}

Result<WeldBead> Flared(const WeldFaces& first, const WeldFaces& second, double depth, double mostGap, bool bothSides) {
    using Out = Result<WeldBead>;
    const ShapeMap ones = SubShapes(UnwrapShape(first.body), TopAbs_FACE);
    const ShapeMap twos = SubShapes(UnwrapShape(second.body), TopAbs_FACE);
    const TopoDS_Face* one = FaceAt(ones, first);
    const TopoDS_Face* two = FaceAt(twos, second);
    if (!one || !two) {
        return Out::Failure("A face of the weld is gone");
    }
    const auto flare = FlareBetween(*one, *two, mostGap);
    if (!flare) {
        return Out::Failure(flare.error);
    }
    const Flare& f = flare.value;
    const double outside = f.otherRadius > 0.0 ? std::min(f.radius, f.otherRadius) : f.radius;
    const double deep = depth > 0.0 ? depth : 0.5 * outside;
    if (deep >= outside) {
        return Out::Failure("The weld must be less deep than the radius of the bar");
    }
    const gp_Vec along(f.axis.Direction());
    const gp_Vec side = along.Crossed(f.toOther);
    std::vector<TopoDS_Shape> solids;
    WeldBead out;
    for (const double turn : {1.0, -1.0}) {
        if (turn < 0.0 && !bothSides) {
            break;
        }
        // A block from the middle of the bar to the other part, or to the middle of the other bar.
        const gp_Pnt corner = f.axis.Location().Translated(along * f.from + side * (turn * (outside - deep)));
        const auto at = [&](double toOther, double outwards) { return corner.Translated(f.toOther * toOther + side * (turn * outwards)); };
        const double reach = f.radius + f.otherRadius;
        BRepBuilderAPI_MakePolygon border(at(0.0, 0.0), at(reach, 0.0), at(reach, deep), at(0.0, deep), true);
        const TopoDS_Shape block = BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(border.Wire()).Face(), along * (f.to - f.from)).Shape();
        const auto solid = Checked(OutsideOf(block, {UnwrapShape(first.body), UnwrapShape(second.body)}, true), "The groove beside the bar could not be filled");
        if (!solid) {
            return Out::Failure(solid.error);
        }
        solids.push_back(UnwrapShape(solid.value));
        out.length += f.to - f.from;
    }
    const gp_Pnt middle = f.axis.Location().Translated(along * (0.5 * (f.from + f.to)) + f.toOther * f.radius);
    out.middle = {middle.X(), middle.Y(), middle.Z()};
    out.shape = Collected(solids);
    return Out::Success(std::move(out));
}

using Span = std::pair<double, double>;

/// Where a line is inside a body.
std::vector<Span> InsideOf(const TopoDS_Shape& body, const gp_Lin& line) {
    IntCurvesFace_ShapeIntersector ray;
    ray.Load(body, 1.0e-6);
    constexpr double kFar = 1.0e5;
    ray.Perform(line, -kFar, kFar);
    std::vector<double> at;
    for (int i = 1; ray.IsDone() && i <= ray.NbPnt(); ++i) {
        at.push_back(ray.WParameter(i));
    }
    std::sort(at.begin(), at.end());
    at.erase(std::unique(at.begin(), at.end(), [](double a, double b) { return b - a < 1.0e-5; }), at.end());
    std::vector<Span> out;
    for (std::size_t i = 0; i + 1 < at.size(); i += 2) {
        out.emplace_back(at[i], at[i + 1]);
    }
    return out;
}

/// How far a fused weld goes along a line through both parts.
struct Melt {
    double from = 0.0;
    double to = 0.0;
    double gap = 0.0;
};
std::optional<Melt> MeltAt(const TopoDS_Shape& first, const TopoDS_Shape& second, const gp_Lin& line, const FusedBead& bead) {
    std::optional<Melt> out;
    double nearest = std::numeric_limits<double>::max();
    const auto deep = [&](const Span& span) { return bead.depth > 0.0 ? std::min(bead.depth, span.second - span.first) : 0.5 * (span.second - span.first); };
    for (const auto& one : InsideOf(first, line)) {
        for (const auto& two : InsideOf(second, line)) {
            const Span& below = one.first < two.first ? one : two;
            const Span& above = one.first < two.first ? two : one;
            const double gap = above.first - below.second;
            const double middle = std::abs(0.5 * (above.first + below.second)); // The point of the sketch is at 0
            if (std::abs(gap) <= bead.mostGap && middle < nearest) {
                nearest = middle;
                out = Melt{below.second - deep(below), above.first + deep(above), std::max(gap, 0.0)};
            }
        }
    }
    return out;
}

Result<GrooveWeld> Fused(const Shape& first, const Shape& second, const FusedBead& bead) {
    using Out = Result<GrooveWeld>;
    const gp_Dir through = ToDirection(bead.through);
    std::vector<TopoDS_Shape> solids;
    GrooveWeld out;
    const auto meltAt = [&](const gp_Pnt& at) { return MeltAt(UnwrapShape(first), UnwrapShape(second), gp_Lin(at, through), bead); };
    const auto add = [&](const TopoDS_Shape& solid, const gp_Pnt& middle, const Melt& melt, double length) {
        solids.push_back(solid);
        out.bead.length += length;
        out.bead.gap = std::max(out.bead.gap, melt.gap);
        out.bead.middle = {middle.X(), middle.Y(), middle.Z()};
    };
    for (const auto& spot : bead.spots) {
        const gp_Pnt at = ToPoint(spot);
        const auto melt = meltAt(at);
        if (!melt) {
            return Out::Failure("The parts do not lie on each other at every point");
        }
        const gp_Ax2 frame(at.Translated(gp_Vec(through) * melt->from), through);
        add(BRepPrimAPI_MakeCylinder(frame, 0.5 * bead.width, melt->to - melt->from).Shape(), at, *melt, 0.0);
    }
    for (const auto& line : bead.lines) {
        const gp_Pnt from = ToPoint(line[0]);
        const gp_Pnt to = ToPoint(line[1]);
        const gp_Pnt middle((from.XYZ() + to.XYZ()) * 0.5);
        const auto melt = meltAt(middle);
        const double length = from.Distance(to);
        if (!melt || length < kTouch) {
            return Out::Failure("The parts do not lie on each other along every line");
        }
        const gp_Vec along = gp_Vec(from, to).Normalized();
        const gp_Vec across = gp_Vec(through).Crossed(along);
        const gp_Pnt corner = from.Translated(gp_Vec(through) * melt->from - across * (0.5 * bead.width));
        add(BRepPrimAPI_MakeBox(gp_Ax2(corner, through, gp_Dir(along)), length, bead.width, melt->to - melt->from).Shape(), middle, *melt, length);
    }
    const TopoDS_Shape tool = Joined(solids);
    const auto one = KernelAdapter::Boolean(first, WrapShape(tool), BooleanOp::Cut, &out.firstHistory);
    const auto two = KernelAdapter::Boolean(second, WrapShape(tool), BooleanOp::Cut, &out.secondHistory);
    if (!one || !two) {
        return Out::Failure(one ? two.error : one.error);
    }
    out.first = one.value;
    out.second = two.value;
    out.bead.shape = Collected({tool});
    return Out::Success(std::move(out));
}

bool AreChosen(const WeldFaces& first, const WeldFaces& second) {
    return !first.body.IsNull() && !second.body.IsNull() && !first.faces.empty() && !second.faces.empty();
}

} // namespace

Result<WeldBead> MakePlugBead(const WeldFaces& first, const WeldFaces& second, double depth, double mostGap) {
    if (!AreChosen(first, second) || depth < 0.0) {
        return Result<WeldBead>::Failure(depth < 0.0 ? "The depth cannot be below 0" : "Select a face of each part");
    }
    return Guarded("The hole could not be filled", [&] { return Plug(first, second, depth, mostGap); });
}

Result<WeldBead> MakeCapBead(const WeldFaces& first, const WeldFaces& second, const CapBead& bead) {
    using Out = Result<WeldBead>;
    if (!AreChosen(first, second)) {
        return Out::Failure("Select a face of each part");
    }
    if (bead.width <= 0.0 || bead.height <= 0.0 || bead.height > 0.5 * bead.width) {
        return Out::Failure("The weld must be larger than 0, and at most half as high as it is wide");
    }
    if (const char* problem = SpansProblem(bead.spans)) {
        return Out::Failure(problem);
    }
    return Guarded("The weld could not be made", [&] { return Cap(first, second, bead); });
}

Result<WeldBead> MakeFlareBead(const WeldFaces& first, const WeldFaces& second, double depth, double mostGap, bool bothSides) {
    if (!AreChosen(first, second) || depth < 0.0) {
        return Result<WeldBead>::Failure(depth < 0.0 ? "The depth cannot be below 0" : "Select a face of each part");
    }
    return Guarded("The groove beside the bar could not be filled", [&] { return Flared(first, second, depth, mostGap, bothSides); });
}

Result<GrooveWeld> MakeFusedBead(const Shape& first, const Shape& second, const FusedBead& bead) {
    using Out = Result<GrooveWeld>;
    if (first.IsNull() || second.IsNull() || UnwrapShape(first).IsSame(UnwrapShape(second))) {
        return Out::Failure("Select two parts that lie on each other");
    }
    if (bead.spots.empty() && bead.lines.empty()) {
        return Out::Failure("The sketch has no points or lines for the weld");
    }
    if (bead.width <= 0.0 || bead.depth < 0.0) {
        return Out::Failure("The size of the weld must be larger than 0");
    }
    return Guarded("The weld could not be made", [&] { return Fused(first, second, bead); });
}

} // namespace spark3d::kernel
