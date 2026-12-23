#include "sheet_edge.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepIntCurveSurface_Inter.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::sheetmetal {

kernel::Result<SheetEdge> ReadEdge(const TopoDS_Solid& solid, const TopoDS_Edge& edge) {
    using Out = kernel::Result<SheetEdge>;
    const char* const kNotAnEdge = "Pick a straight edge where the sheet ends";
    const BRepAdaptor_Curve curve(edge);
    if (curve.GetType() != GeomAbs_Line) {
        return Out::Failure(kNotAnEdge);
    }
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, faces);
    std::vector<TopoDS_Face> sides;
    for (const auto& face : faces.FindFromKey(edge)) {
        sides.push_back(TopoDS::Face(face));
    }
    if (sides.size() != 2) {
        return Out::Failure(kNotAnEdge);
    }

    const gp_Pnt start = curve.Value(curve.FirstParameter());
    const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
    std::optional<SheetEdge> best;
    for (int i = 0; i < 2; ++i) {
        const auto& skin = sides[static_cast<std::size_t>(i)];
        const auto& side = sides[static_cast<std::size_t>(1 - i)];
        if (BRepAdaptor_Surface(skin, false).GetType() != GeomAbs_Plane ||
            BRepAdaptor_Surface(side, false).GetType() != GeomAbs_Plane) {
            continue;
        }
        const auto up = NormalAt(skin, middle);
        const auto out = NormalAt(side, middle);
        if (!up || !out || !up->IsNormal(*out, kAngleTolerance)) {
            continue;
        }
        // Close to the edge, the way through the sheet is its thickness.
        const gp_Pnt inset = middle.Translated(gp_Vec(*out) * (-10.0 * kLengthTolerance));
        const double depth = MaterialDepth(solid, inset, up->Reversed());
        if (depth > 0.0 && (!best || depth < best->thickness)) {
            SheetEdge read;
            read.up = gp_Vec(*up);
            read.out = gp_Vec(*out);
            read.along = gp_Vec(curve.Line().Direction());
            read.origin = start;
            read.length = curve.LastParameter() - curve.FirstParameter();
            read.thickness = depth;
            best = read;
        }
    }
    return best ? Out::Success(*best) : Out::Failure(kNotAnEdge);
}

std::pair<double, double> SpanBehind(const TopoDS_Solid& solid, const SheetEdge& edge, double inset) {
    const double middle = 0.5 * edge.length;
    double low = 0.0;
    double high = edge.length;
    const gp_Lin line(edge.At(middle, -inset, -0.5 * edge.thickness), gp_Dir(edge.along));
    BRepIntCurveSurface_Inter hits;
    for (hits.Init(solid, line, 1.0e-7); hits.More(); hits.Next()) {
        const double at = middle + hits.W();
        if (at < middle) {
            low = std::max(low, at);
        } else {
            high = std::min(high, at);
        }
    }
    return {low, high};
}

TopoDS_Shape Block(const SheetEdge& edge, double a1, double a2, double o1, double o2, double u1, double u2) {
    const gp_Pnt corners[] = {edge.At(a1, o1, u1), edge.At(a2, o1, u1), edge.At(a2, o2, u1), edge.At(a1, o2, u1)};
    BRepBuilderAPI_MakeWire wire;
    for (int i = 0; i < 4; ++i) {
        wire.Add(BRepBuilderAPI_MakeEdge(corners[i], corners[(i + 1) % 4]).Edge());
    }
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire.Wire(), true).Face(), edge.up * (u2 - u1)).Shape();
}

TopoDS_Shape Relief(const SheetEdge& edge, BendReliefType type, double end, double side, double width,
                    double depth, double bendAt) {
    const double t = edge.thickness;
    const double reach = end + side * width;
    const double low = std::min(end, reach);
    const double high = std::max(end, reach);
    if (type == BendReliefType::Rectangular) {
        return Block(edge, low, high, -bendAt - depth, 0.0, -t, 0.0);
    }
    const double radius = 0.5 * width;
    const double straight = -bendAt - std::max(depth - radius, 0.0);
    const gp_Pnt a = edge.At(low, 0.0, -t);
    const gp_Pnt b = edge.At(low, straight, -t);
    const gp_Pnt tip = edge.At(0.5 * (low + high), straight - radius, -t);
    const gp_Pnt c = edge.At(high, straight, -t);
    const gp_Pnt d = edge.At(high, 0.0, -t);
    BRepBuilderAPI_MakeWire wire;
    if (a.Distance(b) > 1.0e-6) {
        wire.Add(BRepBuilderAPI_MakeEdge(a, b).Edge());
    }
    wire.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(b, tip, c).Value()).Edge());
    if (c.Distance(d) > 1.0e-6) {
        wire.Add(BRepBuilderAPI_MakeEdge(c, d).Edge());
    }
    wire.Add(BRepBuilderAPI_MakeEdge(d, a).Edge());
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire.Wire(), true).Face(), edge.up * t).Shape();
}

namespace {

TopoDS_Shape Join(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    if (a.IsNull() || b.IsNull()) {
        return a.IsNull() ? b : a;
    }
    BRepAlgoAPI_Fuse fuse(a, b);
    return fuse.IsDone() ? fuse.Shape() : TopoDS_Shape();
}

/// The folded strip between `a1` and `a2`, as one solid with a face for every bend and leg.
TopoDS_Shape FoldedStrip(const SheetEdge& edge, const EdgeFoldSpec& spec, double a1, double a2, double bendAt) {
    // In the section: `inner` runs along the inside of the folds and `outer` along the outside.
    const gp_Vec up = spec.flipped ? -edge.up : edge.up;
    gp_Vec forward = edge.out;
    gp_Vec inward = up;
    const gp_Dir turn(edge.out.Crossed(up));
    gp_Pnt inner = edge.At(a1, -bendAt, spec.flipped ? -edge.thickness : 0.0);
    const auto outerOf = [&] { return inner.Translated(inward * -edge.thickness); };
    const gp_Pnt innerStart = inner;
    const gp_Pnt outerStart = outerOf();

    BRepBuilderAPI_MakeWire wire;
    std::vector<TopoDS_Edge> back;
    for (const auto& step : spec.steps) {
        const double radius = std::max(step.radiusMm, kSmallestRadius);
        const double angle = step.angleDeg * std::numbers::pi / 180.0;
        const gp_Pnt outer = outerOf();
        // A fold back has its center on the other side of the sheet.
        const gp_Ax1 axis(angle > 0.0 ? inner.Translated(inward * radius) : outer.Translated(inward * -radius), turn);
        const auto arc = [&](const gp_Pnt& from) {
            return BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(from, from.Rotated(axis, 0.5 * angle),
                                                              from.Rotated(axis, angle))
                                               .Value())
                .Edge();
        };
        wire.Add(arc(inner));
        back.push_back(arc(outer));
        inner.Rotate(axis, angle);
        forward.Rotate(axis, angle);
        inward.Rotate(axis, angle);
        if (step.legMm > kLengthTolerance) {
            const gp_Pnt outerFrom = outerOf();
            const gp_Pnt innerFrom = inner;
            inner.Translate(forward * step.legMm);
            wire.Add(BRepBuilderAPI_MakeEdge(innerFrom, inner).Edge());
            back.push_back(BRepBuilderAPI_MakeEdge(outerFrom, outerOf()).Edge());
        }
    }
    wire.Add(BRepBuilderAPI_MakeEdge(inner, outerOf()).Edge());
    for (auto it = back.rbegin(); it != back.rend(); ++it) {
        wire.Add(*it);
    }
    wire.Add(BRepBuilderAPI_MakeEdge(outerStart, innerStart).Edge());
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire.Wire(), true).Face(), edge.along * (a2 - a1)).Shape();
}

struct Fold {
    SheetEdge edge;
    double bendAt = 0.0; // How far behind the edge the bend starts
    TopoDS_Shape strip;
    TopoDS_Shape removed;
};

/// Cuts two folds that would run into each other along the line halfway between their edges.
bool Miter(Fold& a, Fold& b, double gap) {
    BRepAlgoAPI_Common common(a.strip, b.strip);
    if (!common.IsDone() || VolumeOf(common.Shape()) < 1.0e-6) {
        return true;
    }
    const auto ends = [](const SheetEdge& e) {
        return std::vector<std::pair<gp_Pnt, gp_Vec>>{{e.origin, e.along}, {e.At(e.length, 0.0, 0.0), -e.along}};
    };
    for (const auto& [cornerA, alongA] : ends(a.edge)) {
        for (const auto& [cornerB, alongB] : ends(b.edge)) {
            if (cornerA.Distance(cornerB) > a.edge.thickness + kLengthTolerance ||
                !a.edge.up.IsParallel(b.edge.up, kAngleTolerance)) {
                continue;
            }
            const gp_Vec across = alongA - alongB;
            if (across.Magnitude() < kAngleTolerance) {
                return false;
            }
            const gp_Dir towardsA(across);
            const auto keep = [&](Fold& fold, const gp_Dir& side) {
                // Everything on the far side of the plane, less half the gap
                const double size = 4.0 * (a.edge.length + b.edge.length) + 1.0e3;
                const gp_Pln plane(cornerA.Translated(gp_Vec(side) * (0.5 * gap)), side);
                const TopoDS_Face face = BRepBuilderAPI_MakeFace(plane, -size, size, -size, size).Face();
                const TopoDS_Shape cutter = BRepPrimAPI_MakePrism(face, gp_Vec(side) * -size).Shape();
                BRepAlgoAPI_Cut cut(fold.strip, cutter);
                fold.strip = cut.IsDone() ? cut.Shape() : TopoDS_Shape();
            };
            keep(a, towardsA);
            keep(b, towardsA.Reversed());
            return !a.strip.IsNull() && !b.strip.IsNull();
        }
    }
    return false;
}

/// How far behind the edge the bend starts.
double BendStart(const SheetEdge& edge, const EdgeFoldSpec& spec) {
    if (spec.position == BendPosition::FromEdge) {
        return 0.0;
    }
    const FoldStep& first = spec.steps.front();
    const double reach = std::max(first.radiusMm, kSmallestRadius) +
                         (spec.position == BendPosition::MaterialInside ? edge.thickness : 0.0);
    return first.angleDeg >= 90.0 ? reach : reach * std::tan(first.angleDeg * std::numbers::pi / 360.0);
}

/// Cuts the hole where the bends of two folds meet at a corner of the sheet.
kernel::Result<bool> RelieveCorner(Fold& a, Fold& b, const EdgeFoldSpec& spec) {
    using Out = kernel::Result<bool>;
    const double t = a.edge.thickness;
    const auto ends = [](const SheetEdge& e) { return std::array{e.origin, e.At(e.length, 0.0, 0.0)}; };
    for (const auto& cornerA : ends(a.edge)) {
        for (const auto& cornerB : ends(b.edge)) {
            const double slope = a.edge.along.Dot(b.edge.out);
            if (cornerA.Distance(cornerB) > t + kLengthTolerance || !a.edge.up.IsParallel(b.edge.up, kAngleTolerance) ||
                std::abs(slope) < 0.05) {
                continue;
            }
            // Where the lines meet at which the two bends start
            const gp_Pnt onA = cornerA.Translated(a.edge.out * -a.bendAt);
            const gp_Pnt center = onA.Translated(
                a.edge.along * ((gp_Vec(onA, cornerB).Dot(b.edge.out) - b.bendAt) / slope));
            if (spec.cornerSizeMm <= 0.0) {
                return Out::Failure("The size of the corner relief must be positive");
            }
            const double half = 0.5 * spec.cornerSizeMm;
            const double rise = std::max(spec.steps.front().radiusMm, kSmallestRadius) + 2.0 * t;
            const auto tool = [&](double low, double high) -> TopoDS_Shape {
                const gp_Pnt foot = center.Translated(a.edge.up * low);
                if (spec.cornerRelief == CornerRelief::Round) {
                    return BRepPrimAPI_MakeCylinder(gp_Ax2(foot, gp_Dir(a.edge.up)), half, high - low).Shape();
                }
                const gp_Pnt corner = foot.Translated((a.edge.along + a.edge.out) * -half);
                BRepBuilderAPI_MakePolygon ring(corner, corner.Translated(a.edge.along * spec.cornerSizeMm),
                                                corner.Translated((a.edge.along + a.edge.out) * spec.cornerSizeMm),
                                                corner.Translated(a.edge.out * spec.cornerSizeMm), true);
                return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(ring.Wire(), true).Face(), a.edge.up * (high - low))
                    .Shape();
            };
            a.removed = Join(a.removed, tool(-t, 0.0));
            for (Fold* fold : {&a, &b}) {
                fold->strip = CutAway(fold->strip, tool(-t - rise, rise));
                if (fold->strip.IsNull()) {
                    return Out::Failure("Nothing is left of a fold beside the corner relief");
                }
            }
        }
    }
    return Out::Success(true);
}

kernel::Result<Fold> MakeFold(const TopoDS_Solid& solid, const TopoDS_Edge& picked, const EdgeFoldSpec& spec,
                              const SheetMetalRule& rule) {
    using Out = kernel::Result<Fold>;
    const auto read = ReadEdge(solid, picked);
    if (!read) {
        return Out::Failure(read.error);
    }
    Fold fold;
    fold.edge = read.value;
    const SheetEdge& edge = fold.edge;
    const double t = edge.thickness;
    const double bendAt = BendStart(edge, spec);
    fold.bendAt = bendAt;

    const auto [low, high] = SpanBehind(solid, edge, bendAt + 10.0 * kLengthTolerance);
    double a1 = low;
    double a2 = high;
    if (spec.width == FlangeWidth::Centered) {
        if (spec.widthMm > edge.length + kLengthTolerance) {
            return Out::Failure("The width is larger than the edge");
        }
        a1 = std::max(low, 0.5 * (edge.length - spec.widthMm));
        a2 = std::min(high, 0.5 * (edge.length + spec.widthMm));
    } else if (spec.width == FlangeWidth::Offsets) {
        if (spec.startOffsetMm < 0.0 || spec.endOffsetMm < 0.0) {
            return Out::Failure("The offsets cannot be negative");
        }
        a1 = std::max(low, spec.startOffsetMm);
        a2 = std::min(high, edge.length - spec.endOffsetMm);
    }
    if (a2 - a1 < kLengthTolerance) {
        return Out::Failure("Nothing is left of the width of the flange");
    }

    if (bendAt > 0.0) {
        fold.removed = Block(edge, a1, a2, -bendAt, 0.0, -t, 0.0);
    }
    if (spec.relief != BendReliefType::None && rule.reliefWidthMm > 0.0 && rule.reliefDepthMm > 0.0) {
        if (spec.cornerReliefs) {
            const double half = 0.5 * rule.reliefWidthMm;
            if (rule.reliefWidthMm < 0.25 * edge.length) {
                for (const double end : {0.0, edge.length}) {
                    // The outer half lies beside the sheet and cuts nothing.
                    const TopoDS_Shape slot =
                        spec.relief == BendReliefType::Rectangular
                            ? Block(edge, end - half, end + half, -rule.reliefDepthMm, 0.0, -t, 0.0)
                            : Relief(edge, spec.relief, end - half, 1.0, rule.reliefWidthMm, half, 0.0);
                    fold.removed = Join(fold.removed, slot);
                }
            }
        } else {
            for (const auto& [end, side] : {std::pair(a1, -1.0), std::pair(a2, 1.0)}) {
                // Only where the sheet goes on beside the bend
                const double beside = side < 0.0 ? end - low : high - end;
                if (beside > kLengthTolerance) {
                    fold.removed = Join(fold.removed, Relief(edge, spec.relief, end, side,
                                                             std::min(rule.reliefWidthMm, beside),
                                                             rule.reliefDepthMm, bendAt));
                }
            }
        }
    }
    fold.strip = FoldedStrip(edge, spec, a1, a2, bendAt);
    return Out::Success(std::move(fold));
}

} // namespace

kernel::Result<double> SheetMetalEngine::MeasureThickness(const kernel::Shape& sheet, int edge) {
    using Out = kernel::Result<double>;
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    const ShapeMap edges = SubShapes(solid, TopAbs_EDGE);
    if (edge < 0 || edge >= edges.Extent()) {
        return Out::Failure("Edge not found");
    }
    return Guarded("The thickness could not be measured", [&] {
        const auto read = ReadEdge(solid, TopoDS::Edge(edges(edge + 1)));
        return read ? Out::Success(read.value.thickness) : Out::Failure(read.error);
    });
}

kernel::Result<FoldPath> SheetMetalEngine::PathOfFold(const kernel::Shape& sheet, const EdgeFoldSpec& spec) {
    using Out = kernel::Result<FoldPath>;
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    const ShapeMap edges = SubShapes(solid, TopAbs_EDGE);
    if (spec.edges.empty() || spec.steps.empty() || spec.edges.front() < 0 || spec.edges.front() >= edges.Extent()) {
        return Out::Failure("Edge not found");
    }
    return Guarded("The fold could not be measured", [&] {
        const auto read = ReadEdge(solid, TopoDS::Edge(edges(spec.edges.front() + 1)));
        if (!read) {
            return Out::Failure(read.error);
        }
        const SheetEdge& edge = read.value;
        const FoldStep& step = spec.steps.front();
        double middle = 0.5 * edge.length;
        if (spec.width == FlangeWidth::Offsets) {
            middle += 0.5 * (spec.startOffsetMm - spec.endOffsetMm);
        }
        const gp_Vec up = spec.flipped ? -edge.up : edge.up;
        const gp_Pnt inside = edge.At(middle, -BendStart(edge, spec), spec.flipped ? -edge.thickness : 0.0);
        const gp_Ax1 axis(inside.Translated(up * std::max(step.radiusMm, kSmallestRadius)), gp_Dir(edge.out.Crossed(up)));
        const double angle = step.angleDeg * std::numbers::pi / 180.0;
        const gp_Vec way = edge.out.Rotated(axis, angle);
        const auto point = [](const gp_Pnt& p) { return kernel::Vec3{p.X(), p.Y(), p.Z()}; };
        const auto vector = [](const gp_Vec& v) { return kernel::Vec3{v.X(), v.Y(), v.Z()}; };
        FoldPath path;
        path.axis = {point(axis.Location()), vector(gp_Vec(axis.Direction()))};
        path.flat = vector(edge.out);
        path.way = vector(way);
        path.up = vector(up);
        path.insideTip = point(inside.Rotated(axis, angle).Translated(way * step.legMm));
        path.outsideTip = point(inside.Translated(up * -edge.thickness).Rotated(axis, angle).Translated(way * step.legMm));
        path.edgeStart = point(edge.At(0.0, 0.0, 0.0));
        path.edgeEnd = point(edge.At(edge.length, 0.0, 0.0));
        return Out::Success(path);
    });
}

kernel::Result<EdgeFold> SheetMetalEngine::FoldAtEdges(
    const kernel::Shape& sheet, const EdgeFoldSpec& spec, const SheetMetalRule& rule) {
    using Out = kernel::Result<EdgeFold>;
    const TopoDS_Solid original = OnlySolid(kernel::OcctShape(sheet));
    if (original.IsNull()) {
        return Out::Failure("Only a body that is one solid piece can be folded");
    }
    if (spec.edges.empty() || spec.steps.empty()) {
        return Out::Failure("Pick at least one edge");
    }
    if (spec.steps.front().angleDeg <= 0.0) {
        return Out::Failure("The first fold must have an angle of more than 0 degrees");
    }
    for (const auto& step : spec.steps) {
        if (step.angleDeg == 0.0 || std::abs(step.angleDeg) >= 360.0 || step.radiusMm < 0.0 || step.legMm < 0.0) {
            return Out::Failure("The angle must be less than 360 degrees and not 0, and lengths cannot be negative");
        }
    }
    return Guarded("The sheet could not be folded", [&] {
        const TopoDS_Solid solid = TopoDS::Solid(BRepBuilderAPI_Copy(original).Shape());
        const ShapeMap edges = SubShapes(solid, TopAbs_EDGE);
        std::vector<Fold> folds;
        for (const int index : spec.edges) {
            if (index < 0 || index >= edges.Extent()) {
                return Out::Failure("Edge not found");
            }
            auto fold = MakeFold(solid, TopoDS::Edge(edges(index + 1)), spec, rule);
            if (!fold) {
                return Out::Failure(fold.error);
            }
            folds.push_back(std::move(fold.value));
        }
        const char* const kCollision = "The folds would run into each other";
        for (std::size_t i = 0; i < folds.size(); ++i) {
            for (std::size_t j = i + 1; j < folds.size(); ++j) {
                if (!Miter(folds[i], folds[j], spec.miterGapMm)) {
                    return Out::Failure(kCollision);
                }
                if (spec.cornerRelief != CornerRelief::None) {
                    if (const auto done = RelieveCorner(folds[i], folds[j], spec); !done) {
                        return Out::Failure(done.error);
                    }
                }
            }
        }

        TopoDS_Shape removed;
        TopoDS_Shape added;
        for (const auto& fold : folds) {
            removed = Join(removed, fold.removed);
            added = Join(added, fold.strip);
        }
        if (added.IsNull()) {
            return Out::Failure("The folds could not be joined");
        }
        TopoDS_Shape rest = solid;
        if (!removed.IsNull()) {
            BRepAlgoAPI_Cut cut(solid, removed);
            if (!cut.IsDone()) {
                return Out::Failure("The sheet could not be cut back for the bend");
            }
            rest = cut.Shape();
        }
        BRepAlgoAPI_Common overlap(rest, added);
        if (!overlap.IsDone() || VolumeOf(overlap.Shape()) > 1.0e-6 * VolumeOf(added) + 1.0e-6) {
            return Out::Failure("The fold would run into the part");
        }
        return Out::Success({removed.IsNull() ? kernel::Shape() : kernel::FromOcctShape(removed),
                             kernel::FromOcctShape(added)});
    });
}

} // namespace spark3d::sheetmetal
