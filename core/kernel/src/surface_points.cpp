#include "spark3d/kernel/surface_points.hpp"

#include "occt_helpers.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxSurface.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Precision.hxx>
#include <ShapeFix_Face.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr double kSewing = 1.0e-3; // In mm, as for the other surfaces
constexpr double kStill = 1.0e-4;  // A border that moves less stays with its neighbor
constexpr int kDegree = 3;

struct Range {
    double low = 0.0;
    double high = 1.0;
    bool closed = false;
    std::array<bool, 2> isPoint{}; // The border at this end has no length, such as the pole of a sphere

    [[nodiscard]] double Length() const { return high - low; }
};

/// A face with the area of its surface that the net covers.
struct Ground {
    TopoDS_Face face;
    occ::handle<Geom_Surface> surface;
    Range u;
    Range v;
    bool trimmed = false; // Its borders are not just the sides of the area
};

/// Places of the points in one direction: their parameters.
std::vector<double> PlacesOf(const Range& range, int count) {
    std::vector<double> places;
    for (int i = 0; i < count; ++i) {
        double part = static_cast<double>(i) / count; // Around a closed face
        if (!range.closed) {
            // The middle of the three knots that belong to the point
            const int spans = count - kDegree;
            double sum = 0.0;
            for (int k = 1; k <= kDegree; ++k) {
                sum += std::clamp(i + k - kDegree, 0, spans);
            }
            part = sum / (kDegree * spans);
        }
        places.push_back(range.low + part * range.Length());
    }
    return places;
}

int HeldAt(const Range& range, int end, BorderHold hold) {
    if (range.closed) {
        return 0;
    }
    return std::max(static_cast<int>(hold), range.isPoint[static_cast<std::size_t>(end)] ? 2 : 0);
}

Result<Ground> GroundOf(const TopoDS_Shape& body, int face) {
    using Out = Result<Ground>;
    const auto faces = SubShapes(body, TopAbs_FACE);
    if (face < 0 || face >= faces.Extent()) {
        return Out::Failure("The face is missing");
    }
    Ground ground;
    ground.face = TopoDS::Face(faces(face + 1));
    ground.surface = BRep_Tool::Surface(ground.face);
    auto& [u0, u1, aroundU, pointU] = ground.u;
    auto& [v0, v1, aroundV, pointV] = ground.v;
    BRepTools::UVBounds(ground.face, u0, u1, v0, v1);
    const double nearU = 1.0e-4 * (u1 - u0);
    const double nearV = 1.0e-4 * (v1 - v0);
    for (TopExp_Explorer it(ground.face, TopAbs_EDGE); it.More(); it.Next()) {
        const auto& edge = TopoDS::Edge(it.Current());
        double first = 0.0;
        double last = 0.0;
        const auto trace = BRep_Tool::CurveOnSurface(edge, ground.face, first, last);
        if (trace.IsNull()) {
            return Out::Failure("The border of the face is damaged");
        }
        std::array<bool, 4> on{true, true, true, true};
        for (int i = 0; i <= 16; ++i) {
            const gp_Pnt2d at = trace->Value(first + (last - first) * i / 16);
            on[0] = on[0] && std::abs(at.X() - u0) < nearU;
            on[1] = on[1] && std::abs(at.X() - u1) < nearU;
            on[2] = on[2] && std::abs(at.Y() - v0) < nearV;
            on[3] = on[3] && std::abs(at.Y() - v1) < nearV;
        }
        const auto side = std::find(on.begin(), on.end(), true) - on.begin();
        if (side == 4) {
            ground.trimmed = true;
        } else if (BRep_Tool::Degenerated(edge)) {
            (side < 2 ? pointU : pointV)[static_cast<std::size_t>(side % 2)] = true;
        } else if (BRep_Tool::IsClosed(edge, ground.face)) {
            (side < 2 ? aroundU : aroundV) = true;
        }
    }
    if (ground.trimmed && (aroundU || aroundV)) {
        return Out::Failure("This face goes all the way around and is trimmed. Split it first");
    }
    return Out::Success(std::move(ground));
}

/// The surface in the area as a plain B-spline with the same parameters.
occ::handle<Geom_BSplineSurface> SplineOf(const Ground& ground) {
    const auto& [surface, u, v] = std::tie(ground.surface, ground.u, ground.v);
    const occ::handle<Geom_Surface> area = new Geom_RectangularTrimmedSurface(surface, u.low, u.high, v.low, v.high);
    const occ::handle<Geom_BSplineSurface> made = GeomConvert::SurfaceToBSplineSurface(area);
    bool fits = !made.IsNull() && !made->IsURational() && !made->IsVRational() && !made->IsUPeriodic() && !made->IsVPeriodic();
    for (int i = 0; i <= 8 && fits; ++i) {
        for (int k = 0; k <= 8 && fits; ++k) {
            const double atU = u.low + u.Length() * i / 8;
            const double atV = v.low + v.Length() * k / 8;
            fits = made->Value(atU, atV).Distance(surface->Value(atU, atV)) < 1.0e-6;
        }
    }
    if (fits) {
        return made;
    }
    const GeomConvert_ApproxSurface near(area, 1.0e-5, GeomAbs_C2, GeomAbs_C2, 9, 9, 64, 1);
    if (!near.HasResult() || near.MaxError() > kSewing) {
        return {};
    }
    // A border without length has to be exactly one point.
    const occ::handle<Geom_BSplineSurface> close = near.Surface();
    for (const int end : {0, 1}) {
        const auto side = static_cast<std::size_t>(end);
        for (int i = 1; u.isPoint[side] && i <= close->NbVPoles(); ++i) {
            close->SetPole(end == 0 ? 1 : close->NbUPoles(), i, surface->Value(end == 0 ? u.low : u.high, v.low));
        }
        for (int i = 1; v.isPoint[side] && i <= close->NbUPoles(); ++i) {
            close->SetPole(i, end == 0 ? 1 : close->NbVPoles(), surface->Value(u.low, end == 0 ? v.low : v.high));
        }
    }
    return close;
}

struct Knots {
    std::vector<double> values;
    std::vector<int> counts;
};

Knots KnotsOf(const Range& range, int count) {
    Knots knots;
    const int spans = range.closed ? count : count - kDegree;
    for (int i = 0; i <= spans; ++i) {
        knots.values.push_back(range.low + range.Length() * i / spans);
        knots.counts.push_back(!range.closed && (i == 0 || i == spans) ? kDegree + 1 : 1);
    }
    return knots;
}

template <typename T>
NCollection_Array1<T> ArrayOf(const std::vector<T>& values) {
    NCollection_Array1<T> array(1, static_cast<int>(values.size()));
    for (std::size_t i = 0; i < values.size(); ++i) {
        array.SetValue(static_cast<int>(i) + 1, values[i]);
    }
    return array;
}

/// How far each place of the area moves, as a surface of offsets.
occ::handle<Geom_BSplineSurface> OffsetsOf(const Ground& ground, const PointNet& net, const std::vector<PointMove>& moves) {
    // Around a closed face, the first pole lies one knot before the start.
    const auto poleOf = [](int index, int count, bool closed) { return closed ? (index + 1) % count + 1 : index + 1; };
    NCollection_Array2<gp_Pnt> poles(1, net.across, 1, net.along);
    poles.Init(gp_Pnt());
    for (const auto& move : moves) {
        poles.SetValue(poleOf(move.column, net.across, ground.u.closed), poleOf(move.row, net.along, ground.v.closed), ToPoint(move.offset));
    }
    const Knots u = KnotsOf(ground.u, net.across);
    const Knots v = KnotsOf(ground.v, net.along);
    const occ::handle<Geom_BSplineSurface> offsets =
        new Geom_BSplineSurface(poles, ArrayOf(u.values), ArrayOf(v.values), ArrayOf(u.counts), ArrayOf(v.counts), kDegree, kDegree,
                                ground.u.closed, ground.v.closed);
    if (ground.u.closed || ground.v.closed) {
        offsets->Segment(ground.u.low, ground.u.high, ground.v.low, ground.v.high); // Cut open where the face closes
    }
    return offsets;
}

/// Both surfaces get the knots and degrees of each other, so that their poles can be added.
bool AddTo(const occ::handle<Geom_BSplineSurface>& surface, const occ::handle<Geom_BSplineSurface>& offsets) {
    const int degreeU = std::max(surface->UDegree(), offsets->UDegree());
    const int degreeV = std::max(surface->VDegree(), offsets->VDegree());
    surface->IncreaseDegree(degreeU, degreeV);
    offsets->IncreaseDegree(degreeU, degreeV);
    const double nearU = 1.0e-9 * (surface->UKnot(surface->NbUKnots()) - surface->UKnot(1));
    const double nearV = 1.0e-9 * (surface->VKnot(surface->NbVKnots()) - surface->VKnot(1));
    surface->InsertUKnots(offsets->UKnots(), offsets->UMultiplicities(), nearU, false);
    surface->InsertVKnots(offsets->VKnots(), offsets->VMultiplicities(), nearV, false);
    offsets->InsertUKnots(surface->UKnots(), surface->UMultiplicities(), nearU, false);
    offsets->InsertVKnots(surface->VKnots(), surface->VMultiplicities(), nearV, false);
    if (surface->NbUPoles() != offsets->NbUPoles() || surface->NbVPoles() != offsets->NbVPoles()) {
        return false;
    }
    for (int i = 1; i <= surface->NbUPoles(); ++i) {
        for (int k = 1; k <= surface->NbVPoles(); ++k) {
            surface->SetPole(i, k, surface->Pole(i, k).Translated(gp_Vec(gp_Pnt(), offsets->Pole(i, k))));
        }
    }
    return true;
}

/// The same borders on another surface with the same parameters.
TopoDS_Shape Trimmed(const Ground& ground, const occ::handle<Geom_BSplineSurface>& surface) {
    const TopoDS_Face forward = TopoDS::Face(ground.face.Oriented(TopAbs_FORWARD));
    const TopoDS_Wire outer = BRepTools::OuterWire(forward);
    const auto copyOf = [&](const TopoDS_Wire& wire) -> TopoDS_Wire {
        BRepBuilderAPI_MakeWire made;
        for (BRepTools_WireExplorer it(wire, forward); it.More(); it.Next()) {
            double first = 0.0;
            double last = 0.0;
            const auto trace = BRep_Tool::CurveOnSurface(it.Current(), forward, first, last);
            BRepBuilderAPI_MakeEdge edge(trace, surface, first, last);
            if (!edge.IsDone()) {
                return {};
            }
            BRepLib::BuildCurve3d(edge.Edge(), 1.0e-5);
            made.Add(TopoDS::Edge(edge.Edge().Oriented(it.Current().Orientation())));
            if (!made.IsDone()) {
                return {};
            }
        }
        return made.Wire();
    };
    const TopoDS_Wire border = copyOf(outer);
    if (border.IsNull()) {
        return {};
    }
    BRepBuilderAPI_MakeFace face(surface, border, true);
    for (TopExp_Explorer it(forward, TopAbs_WIRE); it.More(); it.Next()) {
        if (!it.Current().IsSame(outer)) {
            const TopoDS_Wire hole = copyOf(TopoDS::Wire(it.Current()));
            if (hole.IsNull()) {
                return {};
            }
            face.Add(hole);
        }
    }
    if (!face.IsDone()) {
        return {};
    }
    ShapeFix_Face fix(face.Face());
    fix.Perform();
    return fix.Face();
}

/// True when an edge that another face shares moves away from it.
bool LeavesNeighbor(const TopoDS_Shape& body, const Ground& ground, const Geom_Surface& surface) {
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, faces);
    for (TopExp_Explorer it(ground.face, TopAbs_EDGE); it.More(); it.Next()) {
        const auto& edge = TopoDS::Edge(it.Current());
        const auto& beside = faces.FindFromKey(edge);
        const bool shared = std::any_of(beside.begin(), beside.end(), [&](const auto& face) { return !face.IsSame(ground.face); });
        double first = 0.0;
        double last = 0.0;
        const auto trace = BRep_Tool::CurveOnSurface(edge, ground.face, first, last);
        for (int i = 0; i <= 32 && shared; ++i) {
            const gp_Pnt2d at = trace->Value(first + (last - first) * i / 32);
            if (surface.Value(at.X(), at.Y()).Distance(ground.surface->Value(at.X(), at.Y())) > kStill) {
                return true;
            }
        }
    }
    return false;
}

std::string ProblemOf(const PointNet& net) {
    const auto fits = [](int count) { return count >= 4 && count <= 24; };
    return fits(net.across) && fits(net.along) ? "" : "Use 4 to 24 points in each direction";
}

} // namespace

Result<ControlPoints> ControlPointsOf(const Shape& body, int face, const PointNet& net) {
    using Out = Result<ControlPoints>;
    if (const auto problem = ProblemOf(net); !problem.empty()) {
        return Out::Failure(problem);
    }
    return Guarded("The face has no control points", [&]() -> Out {
        const auto found = GroundOf(body ? UnwrapShape(body) : TopoDS_Shape(), face);
        if (!found) {
            return Out::Failure(found.error);
        }
        const Ground& ground = found.value;
        ControlPoints out;
        out.closedAcross = ground.u.closed;
        out.closedAlong = ground.v.closed;
        const auto across = PlacesOf(ground.u, net.across);
        const auto along = PlacesOf(ground.v, net.along);
        const auto isHeld = [&](const Range& range, int index, int count) {
            return index < HeldAt(range, 0, net.borders) || count - 1 - index < HeldAt(range, 1, net.borders);
        };
        for (int row = 0; row < net.along; ++row) {
            for (int column = 0; column < net.across; ++column) {
                GeomLProp_SLProps spot(ground.surface, across[static_cast<std::size_t>(column)], along[static_cast<std::size_t>(row)], 1,
                                             Precision::Confusion());
                ControlPoint point{row, column, {spot.Value().X(), spot.Value().Y(), spot.Value().Z()}, {}, true};
                if (spot.IsNormalDefined()) {
                    const double way = ground.face.Orientation() == TopAbs_REVERSED ? -1.0 : 1.0;
                    point.normal = {way * spot.Normal().X(), way * spot.Normal().Y(), way * spot.Normal().Z()};
                }
                point.moves = !isHeld(ground.u, column, net.across) && !isHeld(ground.v, row, net.along);
                out.points.push_back(point);
            }
        }
        return Out::Success(std::move(out));
    });
}

Result<Shape> MoveControlPoints(const Shape& body, int face, const PointNet& net, const std::vector<PointMove>& moves) {
    using Out = Result<Shape>;
    constexpr const char* kFailure = "The face would cross itself. Move the points less far";
    const auto points = ControlPointsOf(body, face, net);
    if (!points) {
        return Out::Failure(points.error);
    }
    std::vector<PointMove> used;
    for (const auto& move : moves) {
        if (move.row < 0 || move.row >= net.along || move.column < 0 || move.column >= net.across) {
            return Out::Failure("A moved point is outside of the net");
        }
        if (points.value.points[static_cast<std::size_t>(move.row * net.across + move.column)].moves) {
            used.push_back(move);
        }
    }
    if (std::all_of(used.begin(), used.end(), [](const auto& m) { return std::hypot(m.offset.x, m.offset.y, m.offset.z) < 1.0e-9; })) {
        return Out::Success(body);
    }
    return Guarded(kFailure, [&]() -> Out {
        const TopoDS_Shape& whole = UnwrapShape(body);
        const auto found = GroundOf(whole, face);
        if (!found) {
            return Out::Failure(found.error);
        }
        const Ground& ground = found.value;
        const auto surface = SplineOf(ground);
        if (surface.IsNull() || !AddTo(surface, OffsetsOf(ground, net, used))) {
            return Out::Failure("The face is too uneven to be changed by points");
        }
        if (LeavesNeighbor(whole, ground, *surface)) {
            return Out::Failure("Other faces are joined to this one. Keep the borders in place, or points away from them");
        }
        TopoDS_Shape made;
        if (ground.trimmed) {
            made = Trimmed(ground, surface);
        } else if (BRepBuilderAPI_MakeFace plain(surface, Precision::Confusion()); plain.IsDone()) {
            made = plain.Face();
        }
        if (made.IsNull()) {
            return Out::Failure(kFailure);
        }
        if (ground.face.Orientation() == TopAbs_REVERSED) {
            made.Reverse();
        }
        const auto faces = SubShapes(whole, TopAbs_FACE);
        if (faces.Extent() > 1) {
            BRepBuilderAPI_Sewing sewing(kSewing);
            for (int i = 1; i <= faces.Extent(); ++i) {
                sewing.Add(i == face + 1 ? made : faces(i));
            }
            sewing.Perform();
            made = sewing.SewedShape();
        } else if (SubShapes(whole, TopAbs_SOLID).Extent() == 1) {
            const BRep_Builder builder;
            TopoDS_Shell shell;
            builder.MakeShell(shell);
            builder.Add(shell, made);
            made = shell;
        }
        if (SubShapes(whole, TopAbs_SOLID).Extent() == 1) {
            if (made.IsNull() || made.ShapeType() != TopAbs_SHELL || !BRep_Tool::IsClosed(made)) {
                return Out::Failure(kFailure);
            }
            TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(made)).Solid();
            BRepLib::OrientClosedSolid(solid);
            made = solid;
        }
        if (made.IsNull() || !BRepCheck_Analyzer(made).IsValid()) {
            return Out::Failure(kFailure);
        }
        return Out::Success(WrapShape(made));
    });
}

} // namespace spark3d::kernel
