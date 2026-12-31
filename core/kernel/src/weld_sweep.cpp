#include "weld_sweep.hpp"

#include "kernel_helpers.hpp"
#include "solid_helpers.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeHalfSpace.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <NCollection_List.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::kernel::weld {

namespace {

constexpr double kSame = 1.0e-4; // Outlines that differ by less are the same, in mm

TopoDS_Wire WireOf(const Outline& outline) {
    BRepBuilderAPI_MakeWire wire;
    const auto& points = outline.points;
    const auto isArc = [&](std::size_t i) { return std::find(outline.arcs.begin(), outline.arcs.end(), i) != outline.arcs.end(); };
    for (std::size_t i = 0; i < points.size(); ++i) {
        const gp_Pnt& next = points[(i + 1) % points.size()];
        if (i + 1 < points.size() && isArc(i + 1)) {
            const gp_Pnt& end = points[(i + 2) % points.size()];
            wire.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(points[i], next, end).Value()).Edge());
            ++i;
        } else {
            wire.Add(BRepBuilderAPI_MakeEdge(points[i], next).Edge());
        }
    }
    return wire.Wire();
}

TopoDS_Face FaceOf(const Outline& outline) {
    return BRepBuilderAPI_MakeFace(WireOf(outline), true).Face();
}

double Difference(const Outline& a, const Outline& b) {
    double most = a.points.size() == b.points.size() ? 0.0 : 1.0e9;
    for (std::size_t i = 0; i < std::min(a.points.size(), b.points.size()); ++i) {
        most = std::max(most, a.points[i].Distance(b.points[i]));
    }
    return most;
}

Outline Moved(Outline outline, const gp_Vec& way) {
    for (auto& point : outline.points) {
        point.Translate(way);
    }
    for (auto& toe : outline.toes) {
        toe.at.Translate(way);
    }
    return outline;
}

Outline Turned(Outline outline, const gp_Ax1& axis, double angle) {
    for (auto& point : outline.points) {
        point.Rotate(axis, angle);
    }
    for (auto& toe : outline.toes) {
        toe.at.Rotate(axis, angle);
        toe.normal.Rotate(axis, angle);
    }
    return outline;
}

/// The point where two lines meet, or between them where they pass each other.
gp_Pnt Meeting(const gp_Pnt& a, const gp_Vec& alongA, const gp_Pnt& b, const gp_Vec& alongB) {
    const gp_Vec between(a, b);
    const double c = alongA.Dot(alongB);
    const double divisor = 1.0 - c * c;
    if (divisor < 1.0e-3) {
        return {(a.XYZ() + b.XYZ()) * 0.5};
    }
    const double onA = (between.Dot(alongA) - c * between.Dot(alongB)) / divisor;
    const double onB = (c * between.Dot(alongA) - between.Dot(alongB)) / divisor;
    return {(a.Translated(alongA * onA).XYZ() + b.Translated(alongB * onB).XYZ()) * 0.5};
}

/// One end of the solid along a seam.
struct End {
    Outline outline;      // Straight across the seam
    Outline last;         // Where the solid ends. The same, except at a sharp corner
    bool isSharp = false;
    bool meetsCurve = false; // At a sharp corner, where a flat cut would not fit the other piece
    gp_Vec along;
};

bool IsLine(const Seam& seam) { return GeomAdaptor_Curve(seam.curve).GetType() == GeomAbs_Line; }

struct Piece {
    Seam seam;
    End start;
    End end;
};

/// The outline at a sharp corner, where the two solids meet.
std::vector<gp_Pnt> MiterOf(const End& a, const End& b) {
    std::vector<gp_Pnt> out;
    for (std::size_t i = 0; i < a.outline.points.size(); ++i) {
        out.push_back(Meeting(a.outline.points[i], a.along, b.outline.points[i], b.along));
    }
    // Lines along curved parts can pass each other beside the edge of the part, where they should meet.
    gp_Vec shift;
    for (std::size_t i = 0; i < a.outline.toes.size(); ++i) {
        const auto& one = a.outline.toes[i];
        const auto& two = b.outline.toes[i];
        const double slopeOne = a.along.Dot(two.normal);
        const double slopeTwo = b.along.Dot(one.normal);
        if (std::abs(slopeOne) < 0.05 || std::abs(slopeTwo) < 0.05) {
            continue;
        }
        const gp_Pnt onEdge = one.at.Translated(a.along * (gp_Vec(one.at, two.at).Dot(two.normal) / slopeOne));
        const gp_Pnt also = two.at.Translated(b.along * (gp_Vec(two.at, one.at).Dot(one.normal) / slopeTwo));
        shift += gp_Vec(Meeting(one.at, a.along, two.at, b.along), gp_Pnt((onEdge.XYZ() + also.XYZ()) * 0.5));
    }
    std::for_each(out.begin(), out.end(), [&](gp_Pnt& point) { point.Translate(shift); });
    // The end of a solid is flat.
    const gp_Vec normal = gp_Vec(out.front(), out[1]).Crossed(gp_Vec(out.front(), out.back()));
    const gp_Vec along = a.along + b.along;
    if (const double slope = along.Dot(normal); std::abs(slope) > 1.0e-6) {
        std::for_each(out.begin(), out.end(), [&](gp_Pnt& point) { point.Translate(along * (gp_Vec(point, out.front()).Dot(normal) / slope)); });
    }
    return out;
}

/// Around the corner of the part, where both ends have a point of the outline on the same axis.
TopoDS_Shape CornerPiece(const Piece& before, const Piece& after) {
    const auto& from = before.end.outline;
    const auto& to = after.start.outline;
    const gp_Vec axisWay = before.end.along.Crossed(after.start.along);
    if (axisWay.Magnitude() < 1.0e-3) {
        return {};
    }
    const gp_Ax1 axis(from.points.front(), gp_Dir(axisWay));
    const double angle = before.end.along.Angle(after.start.along);
    if (Difference(Turned(from, axis, angle), to) > 10.0 * kSame) {
        return {};
    }
    // On the inside of a corner, the beads run into each other instead.
    const bool isOutside = std::all_of(from.points.begin(), from.points.end(), [&](const gp_Pnt& point) {
        return gp_Vec(point, point.Rotated(axis, 0.01)).Dot(before.end.along) > -1.0e-9;
    });
    return isOutside ? BRepPrimAPI_MakeRevol(FaceOf(from), axis, angle).Shape() : TopoDS_Shape();
}

/// Cuts away what lies beyond the last outline.
TopoDS_Shape CutAt(const TopoDS_Shape& solid, const End& end, const gp_Vec& outward) {
    const auto& p = end.last.points;
    const std::size_t last = p.size() - 1;
    const gp_Pln plane(p[0], gp_Dir(gp_Vec(p[0], p[1]).Crossed(gp_Vec(p[0], p[last]))));
    const TopoDS_Shape beyond = BRepPrimAPI_MakeHalfSpace(BRepBuilderAPI_MakeFace(plane).Face(), p[0].Translated(outward * 1000.0)).Solid();
    BRepAlgoAPI_Cut cut(solid, beyond);
    return cut.IsDone() ? cut.Shape() : TopoDS_Shape();
}

/// How far the last outline is beyond the one straight across.
double Beyond(const End& end, const gp_Vec& outward) {
    double most = 0.0;
    for (std::size_t i = 0; i < end.last.points.size(); ++i) {
        most = std::max(most, gp_Vec(end.outline.points[i], end.last.points[i]).Dot(outward));
    }
    return most;
}

TopoDS_Shape StraightPiece(const Piece& piece) {
    const gp_Vec along = piece.start.along;
    const double before = piece.start.isSharp ? Beyond(piece.start, along.Reversed()) + 1.0 : 0.0;
    const double after = piece.end.isSharp ? Beyond(piece.end, along) + 1.0 : 0.0;
    const double length = piece.seam.Length();
    TopoDS_Shape out = BRepPrimAPI_MakePrism(FaceOf(Moved(piece.start.outline, along * -before)), along * (length + before + after)).Shape();
    if (piece.start.isSharp) {
        out = CutAt(out, piece.start, along.Reversed());
    }
    if (piece.end.isSharp && !out.IsNull()) {
        out = CutAt(out, piece.end, along);
    }
    return out;
}

/// How far each point of the last outline is beyond the one straight across, along the seam.
std::vector<double> AdvanceOf(const End& end) {
    std::vector<double> out;
    for (std::size_t i = 0; i < end.last.points.size(); ++i) {
        out.push_back(end.isSharp ? gp_Vec(end.outline.points[i], end.last.points[i]).Dot(end.along) : 0.0);
    }
    return out;
}

/// An outline between the ends, at a share of the way. Next to a sharp corner it leans, as the last one does, so
/// that the outlines never cross each other.
std::optional<Outline> OutlineBetween(const Piece& piece, const OutlineAt& outlineAt, double share) {
    const double length = piece.seam.Length();
    const auto middle = outlineAt(piece.seam, piece.seam.At(share * length));
    if (!middle || (!piece.start.isSharp && !piece.end.isSharp)) {
        return middle;
    }
    const auto first = AdvanceOf(piece.start);
    const auto last = AdvanceOf(piece.end);
    Outline out = *middle;
    for (std::size_t i = 0; i < out.points.size(); ++i) {
        const double at = share * length + std::lerp(first[i], last[i], share);
        const double inside = std::clamp(at, 0.0, length);
        const auto own = outlineAt(piece.seam, piece.seam.At(inside));
        if (!own) {
            return std::nullopt;
        }
        out.points[i] = own->points[i].Translated((at < 0.0 ? piece.start.along : piece.end.along) * (at - inside));
    }
    return out;
}

TopoDS_Shape LoftedPiece(const Piece& piece, const OutlineAt& outlineAt) {
    constexpr int kSteps = 16;
    BRepOffsetAPI_ThruSections loft(true, false);
    loft.CheckCompatibility(false);
    loft.AddWire(WireOf(piece.start.last));
    for (int i = 1; i < kSteps; ++i) {
        const auto outline = OutlineBetween(piece, outlineAt, 1.0 * i / kSteps);
        if (!outline) {
            return {};
        }
        loft.AddWire(WireOf(*outline));
    }
    loft.AddWire(WireOf(piece.end.last));
    loft.Build();
    return loft.IsDone() ? loft.Shape() : TopoDS_Shape();
}

TopoDS_Shape SolidOf(const Piece& piece, const OutlineAt& outlineAt) {
    const auto& seam = piece.seam;
    const auto middle = outlineAt(seam, 0.5 * (seam.from + seam.to));
    if (!middle) {
        return {};
    }
    const GeomAdaptor_Curve curve(seam.curve);
    const gp_Pnt start = seam.curve->Value(seam.from);
    if (curve.GetType() == GeomAbs_Line && !piece.start.meetsCurve && !piece.end.meetsCurve) {
        const gp_Vec half(start, seam.curve->Value(0.5 * (seam.from + seam.to)));
        if (Difference(Moved(piece.start.outline, half), *middle) < kSame && Difference(Moved(piece.start.outline, half * 2.0), piece.end.outline) < kSame) {
            return StraightPiece(piece);
        }
    }
    if (curve.GetType() == GeomAbs_Circle && !piece.start.isSharp && !piece.end.isSharp) {
        const gp_Ax1 axis = curve.Circle().Axis();
        const double angle = seam.to - seam.from;
        if (Difference(Turned(piece.start.outline, axis, 0.5 * angle), *middle) < kSame && Difference(Turned(piece.start.outline, axis, angle), piece.end.outline) < kSame) {
            return BRepPrimAPI_MakeRevol(FaceOf(piece.start.outline), angle < 0.0 ? axis.Reversed() : axis, std::abs(angle)).Shape();
        }
    }
    return LoftedPiece(piece, outlineAt);
}

/// A curved seam that ends where it starts becomes two.
std::vector<Seam> WithoutRings(const Chain& chain) {
    std::vector<Seam> out;
    for (const auto& seam : chain.seams) {
        const bool isRing = seam.curve->Value(seam.from).Distance(seam.curve->Value(seam.to)) < 1.0e-3;
        if (!isRing || GeomAdaptor_Curve(seam.curve).GetType() == GeomAbs_Circle) {
            out.push_back(seam);
            continue;
        }
        const double middle = seam.At(0.5 * seam.Length());
        out.push_back(seam);
        out.back().to = middle;
        out.push_back(seam);
        out.back().from = middle;
    }
    return out;
}

} // namespace

TopoDS_Shape Sweep(const Chain& chain, const OutlineAt& outlineAt, WeldCorner corner) {
    std::vector<Piece> pieces;
    for (const auto& seam : WithoutRings(chain)) {
        const auto start = outlineAt(seam, seam.from);
        const auto end = outlineAt(seam, seam.to);
        if (!start || !end) {
            return {};
        }
        pieces.push_back({seam, {*start, *start, false, false, seam.WayAt(seam.from)}, {*end, *end, false, false, seam.WayAt(seam.to)}});
    }
    std::vector<TopoDS_Shape> solids;
    const std::size_t count = pieces.size();
    for (std::size_t i = 0; count > 1 && i < (chain.isClosed ? count : count - 1); ++i) {
        Piece& before = pieces[i];
        Piece& after = pieces[(i + 1) % count];
        const bool isSharp = !GoesOn(before.seam, after.seam);
        if (isSharp && corner == WeldCorner::Round) {
            if (const TopoDS_Shape turn = CornerPiece(before, after); !turn.IsNull()) {
                solids.push_back(turn);
                continue;
            }
        }
        before.end.last.points = MiterOf(before.end, after.start);
        after.start.last.points = before.end.last.points;
        before.end.isSharp = isSharp;
        after.start.isSharp = isSharp;
        before.end.meetsCurve = isSharp && !IsLine(after.seam);
        after.start.meetsCurve = isSharp && !IsLine(before.seam);
    }
    for (const auto& piece : pieces) {
        TopoDS_Shape solid = SolidOf(piece, outlineAt);
        if (solid.IsNull()) {
            return {};
        }
        solids.push_back(std::move(solid));
    }
    return Joined(solids);
}

TopoDS_Shape Joined(const std::vector<TopoDS_Shape>& parts) {
    if (parts.size() == 1) {
        return parts.front();
    }
    NCollection_List<TopoDS_Shape> arguments;
    NCollection_List<TopoDS_Shape> tools;
    arguments.Append(parts.front());
    std::for_each(parts.begin() + 1, parts.end(), [&](const TopoDS_Shape& part) { tools.Append(part); });
    BRepAlgoAPI_Fuse fuse;
    fuse.SetArguments(arguments);
    fuse.SetTools(tools);
    fuse.SetFuzzyValue(1.0e-5);
    fuse.Build();
    if (!fuse.IsDone()) {
        return {};
    }
    ShapeUpgrade_UnifySameDomain unify(fuse.Shape(), true, true, false);
    unify.Build();
    return unify.Shape();
}

TopoDS_Shape OutsideOf(TopoDS_Shape solid, const std::vector<TopoDS_Shape>& parts, bool always) {
    for (const auto& part : parts) {
        if (!always) {
            BRepAlgoAPI_Common common(solid, part);
            if (!common.IsDone() || detail::VolumeOf(common.Shape()) < 1.0e-4) {
                continue;
            }
        }
        BRepAlgoAPI_Cut cut(CopyOf(solid), CopyOf(part));
        if (!cut.IsDone()) {
            return {};
        }
        solid = cut.Shape();
    }
    const ShapeMap solids = SubShapes(solid, TopAbs_SOLID);
    TopoDS_Shape out;
    double most = 0.0;
    for (int i = 1; i <= solids.Extent(); ++i) {
        if (const double volume = detail::VolumeOf(solids.FindKey(i)); volume > most) {
            most = volume;
            out = solids.FindKey(i);
        }
    }
    return out;
}

Vec3 MiddleOf(const Chain& piece) {
    const Seam& seam = piece.seams[piece.seams.size() / 2];
    const gp_Pnt middle = seam.curve->Value(0.5 * (seam.from + seam.to));
    return ToVec3(middle);
}

void Measure(const Chain& piece, const SectionAt& sectionAt, double step, WeldBead& out) {
    constexpr double kMostSections = 400.0; // On a seam
    const auto& seams = piece.seams;
    int run = out.sections.empty() ? 0 : out.sections.back().run + 1;
    bool isRing = piece.isClosed;
    for (std::size_t i = 0; i < seams.size(); ++i) {
        isRing = isRing && GoesOn(seams[i], seams[(i + 1) % seams.size()]);
    }
    for (std::size_t i = 0; i < seams.size(); ++i) {
        const Seam& seam = seams[i];
        const double length = seam.Length();
        out.length += length;
        out.gap = std::max(out.gap, seam.gap);
        if (!sectionAt) {
            continue;
        }
        run += i > 0 && !GoesOn(seams[i - 1], seam) ? 1 : 0;
        const int count = static_cast<int>(std::ceil(std::clamp(length / step, 1.0, kMostSections)));
        for (int k = 0; k < count; ++k) {
            const double parameter = seam.At((k + 0.5) / count * length);
            if (auto section = sectionAt(seam, parameter)) {
                section->along = ToVec3(seam.WayAt(parameter));
                section->length = length / count;
                section->run = run;
                section->isRing = isRing;
                out.sections.push_back(*section);
            }
        }
    }
}

const char* SpansProblem(const WeldSpans& spans) {
    const bool isWrong = spans.each < 0.0 || spans.pitch < 0.0 || spans.count < 0 || (spans.pitch > 0.0 && spans.pitch < spans.each);
    return isWrong ? "The pieces of the weld cannot be longer than the distance from one to the next" : nullptr;
}

} // namespace spark3d::kernel::weld
