#include "spark3d/kernel/surface_blend.hpp"

#include "occt_helpers.hpp"
#include "surface_skin.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <BSplCLib.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomConvert.hxx>
#include <GeomConvert_ApproxSurface.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <NCollection_Array1.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::kernel::blending {

namespace {

using Out = Result<Shape>;

double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(shape, properties);
    return properties.Mass();
}

Out Sewn(const std::vector<TopoDS_Shape>& faces, const char* failure) {
    TopoDS_Shape made = faces.front();
    if (faces.size() > 1) {
        BRepBuilderAPI_Sewing sewing(kSewing);
        for (const auto& face : faces) {
            sewing.Add(face);
        }
        sewing.Perform();
        made = sewing.SewedShape();
    }
    if (made.IsNull() || AreaOf(made) < 1.0e-6 || !BRepCheck_Analyzer(made, true).IsValid()) {
        return Out::Failure(failure);
    }
    return Out::Success(WrapShape(made));
}

/// Sewn along the side where a closed surface meets itself.
TopoDS_Shape FaceFrom(const occ::handle<Geom_BSplineSurface>& surface) {
    BRepBuilderAPI_MakeFace face(surface, Precision::Confusion());
    return face.IsDone() ? TopoDS_Shape(face.Face()) : TopoDS_Shape();
}

/// A face with four sides whose border at v = 0 is the edge. u and v run from 0 to 1.
struct Patch {
    occ::handle<Geom_BSplineSurface> surface;
    bool closed = false;   // In u
    bool turned = false;   // The surface was mirrored, so its normal points the other way
};

bool IsPlain(const Geom_BSplineSurface& s) {
    if (s.IsURational() || s.IsVRational() || s.IsUPeriodic() || s.IsVPeriodic()) {
        return false;
    }
    return s.Continuity() != GeomAbs_C0 && s.Continuity() != GeomAbs_G1;
}

Result<Patch> PatchAt(const FaceBorder& border) {
    using Outcome = Result<Patch>;
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
    BRepTools::UVBounds(border.face, u0, u1, v0, v1);
    const double nearU = 1.0e-4 * (u1 - u0);
    const double nearV = 1.0e-4 * (v1 - v0);
    int side = -1; // 0 and 1: u is constant, 2 and 3: v is
    for (TopExp_Explorer it(border.face, TopAbs_EDGE); it.More(); it.Next()) {
        double first = 0.0;
        double last = 0.0;
        const auto trace = BRep_Tool::CurveOnSurface(TopoDS::Edge(it.Current()), border.face, first, last);
        std::array<bool, 4> on{true, true, true, true};
        for (int i = 0; i <= 16 && !trace.IsNull(); ++i) {
            const gp_Pnt2d at = trace->Value(first + (last - first) * i / 16);
            on[0] = on[0] && std::abs(at.X() - u0) < nearU;
            on[1] = on[1] && std::abs(at.X() - u1) < nearU;
            on[2] = on[2] && std::abs(at.Y() - v0) < nearV;
            on[3] = on[3] && std::abs(at.Y() - v1) < nearV;
        }
        const auto found = std::find(on.begin(), on.end(), true);
        if (trace.IsNull() || found == on.end()) {
            return Outcome::Failure("The face is trimmed. Only a face with four sides, or a tube, can be matched");
        }
        if (it.Current().IsSame(border.edge)) {
            side = static_cast<int>(found - on.begin());
            const double from = side < 2 ? std::abs(trace->Value(first).Y() - trace->Value(last).Y()) / (v1 - v0)
                                         : std::abs(trace->Value(first).X() - trace->Value(last).X()) / (u1 - u0);
            if (from < 1.0 - 1.0e-3) {
                return Outcome::Failure("The side of the face has several edges. Select one with a single edge");
            }
        }
    }
    if (side < 0) {
        return Outcome::Failure("An edge is missing");
    }
    occ::handle<Geom_Surface> base = new Geom_RectangularTrimmedSurface(border.surface, u0, u1, v0, v1);
    occ::handle<Geom_BSplineSurface> made = GeomConvert::SurfaceToBSplineSurface(base);
    if (made.IsNull()) {
        return Outcome::Failure("The face could not be converted");
    }
    if (!IsPlain(*made)) {
        const GeomConvert_ApproxSurface near(base, 0.5 * kExact, GeomAbs_C2, GeomAbs_C2, 9, 9, 64, 1);
        if (!near.HasResult() || near.MaxError() > kSewing) {
            return Outcome::Failure("The face is too uneven to be matched");
        }
        made = near.Surface();
    }
    Patch patch;
    if (side < 2) {
        made->ExchangeUV();
        patch.turned = !patch.turned;
    }
    if (side == 1 || side == 3) {
        made->VReverse();
        patch.turned = !patch.turned;
    }
    NCollection_Array1<double> knots(made->UKnots());
    BSplCLib::Reparametrize(0.0, 1.0, knots);
    made->SetUKnots(knots);
    NCollection_Array1<double> across(made->VKnots());
    BSplCLib::Reparametrize(0.0, 1.0, across);
    made->SetVKnots(across);
    patch.closed = made->Value(0.0, 0.0).Distance(made->Value(1.0, 0.0)) < kSewing &&
                   made->Value(0.0, 0.5).Distance(made->Value(1.0, 0.5)) < kSewing;
    patch.surface = made;
    return Outcome::Success(patch);
}

/// What each of the first poles of a curve over [0, reach] adds to the poles of the whole surface.
/// The surface has all knots that this needs.
std::vector<std::vector<double>> Shares(const Geom_BSplineSurface& surface, int count, double reach) {
    const int degree = surface.VDegree();
    std::vector<std::vector<double>> shares;
    const bool whole = reach >= 1.0;
    for (int i = 0; i < count; ++i) {
        const int poleCount = whole ? degree + 1 : degree + 1 + count;
        NCollection_Array1<gp_Pnt> poles(1, poleCount);
        poles.Init(gp_Pnt());
        poles(i + 1) = gp_Pnt(1.0, 0.0, 0.0);
        NCollection_Array1<double> knots(1, whole ? 2 : 3);
        NCollection_Array1<int> counts(1, knots.Length());
        counts.Init(degree + 1);
        knots(1) = 0.0;
        knots(knots.Upper()) = 1.0;
        if (!whole) {
            knots(2) = reach;
            counts(2) = count;
        }
        occ::handle<Geom_BSplineCurve> curve = new Geom_BSplineCurve(poles, knots, counts, degree);
        for (int k = 2; k < surface.NbVKnots(); ++k) {
            curve->InsertKnot(surface.VKnot(k), surface.VMultiplicity(k), 1.0e-12, false);
        }
        std::vector<double> share;
        for (int k = 1; k <= curve->NbPoles(); ++k) {
            share.push_back(curve->Pole(k).X());
        }
        shares.push_back(std::move(share));
    }
    return shares;
}

} // namespace

} // namespace spark3d::kernel::blending

namespace spark3d::kernel {

using namespace blending;

Out BlendEdges(const BlendRim& from, const BlendRim& to) {
    constexpr const char* kFailure = "The blend would cross itself. Try another tension or less smoothness";
    return Guarded(kFailure, [&]() -> Out {
        for (const auto* rim : {&from, &to}) {
            if (rim->tension < 0.05 || rim->tension > 5.0) {
                return Out::Failure("The tension must be between 0.05 and 5");
            }
        }
        auto a = ChainOf(from);
        auto b = ChainOf(to);
        if (!a || !b) {
            return Out::Failure(a ? b.error : a.error);
        }
        if (a.value.closed != b.value.closed) {
            return Out::Failure("Both sides must be open, or both closed");
        }
        for (const auto& [chain, rim] : {std::pair{&a.value, &from}, std::pair{&b.value, &to}}) {
            if (rim->smoothness != Smoothness::Touching && !chain->IsRound() && HasCorner(*chain)) {
                return Out::Failure("The edges have a corner. The blend can only touch them there");
            }
        }
        // A round edge can start anywhere, so it is the one that follows.
        if (a.value.IsRound() && !b.value.IsRound()) {
            Align(b.value, a.value);
        } else {
            Align(a.value, b.value);
        }
        const bool closed = a.value.IsRound() && b.value.IsRound();
        std::vector<double> cuts{0.0, 1.0};
        for (const auto* chain : {&a.value, &b.value}) {
            if (!chain->IsRound()) {
                cuts.insert(cuts.end(), chain->ends.begin(), chain->ends.end());
            }
        }
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double x, double y) { return y - x < 1.0e-6; }), cuts.end());
        cuts.back() = 1.0;

        AcrossKnots across;
        across.degree = static_cast<int>(from.smoothness) + static_cast<int>(to.smoothness) + 1;
        across.counts = {across.degree + 1, across.degree + 1};
        std::vector<TopoDS_Shape> faces;
        for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
            const double start = cuts[i];
            const double width = cuts[i + 1] - start;
            const double middle = start + 0.5 * width;
            const auto surface = Skin(
                [&](double u) -> std::optional<Poles> {
                    const auto one = a.value.At(start + u * width, middle);
                    const auto two = b.value.At(start + u * width, middle);
                    const double distance = one.link->PointAt(one.part).Distance(two.link->PointAt(two.part));
                    auto poles = EndPoles(one, from, across.degree, distance);
                    const auto rest = EndPoles(two, to, across.degree, distance);
                    if (!poles || !rest) {
                        return std::nullopt;
                    }
                    poles->insert(poles->end(), rest->rbegin(), rest->rend());
                    return poles;
                },
                closed, across);
            if (surface.IsNull()) {
                return Out::Failure("The edges are too uneven for a blend");
            }
            const TopoDS_Shape face = FaceFrom(surface);
            if (face.IsNull()) {
                return Out::Failure(kFailure);
            }
            faces.push_back(face);
        }
        return Sewn(faces, kFailure);
    });
}

Out MatchEdge(const Shape& surface, int edge, const Shape& other, int otherEdge, const MatchSpec& spec) {
    constexpr const char* kFailure = "The surface would cross itself. Try less smoothness or a longer reach";
    return Guarded(kFailure, [&]() -> Out {
        if (spec.reach < 0.05 || spec.reach > 1.0) {
            return Out::Failure("The part that changes must be between 5 and 100 percent");
        }
        const TopoDS_Shape body = surface ? UnwrapShape(surface) : TopoDS_Shape();
        const ShapeMap edges = SubShapes(body, TopAbs_EDGE);
        if (edge < 0 || edge >= edges.Extent()) {
            return Out::Failure("An edge is missing");
        }
        const auto own = BordersOf(body, TopoDS::Edge(edges(edge + 1)));
        if (own.size() != 1) {
            return Out::Failure("Select an open edge of a surface");
        }
        for (TopExp_Explorer it(own.front().face, TopAbs_VERTEX); it.More(); it.Next()) {
            bool onEdge = false;
            for (TopExp_Explorer end(own.front().edge, TopAbs_VERTEX); end.More(); end.Next()) {
                onEdge = onEdge || end.Current().IsSame(it.Current());
            }
            if (!onEdge) {
                continue;
            }
            for (TopExp_Explorer side(own.front().face, TopAbs_EDGE); side.More(); side.Next()) {
                for (TopExp_Explorer end(side.Current(), TopAbs_VERTEX); end.More(); end.Next()) {
                    if (end.Current().IsSame(it.Current()) && BordersOf(body, TopoDS::Edge(side.Current())).size() > 1) {
                        return Out::Failure("Other faces are joined to the sides of this one, and would come apart");
                    }
                }
            }
        }
        auto patch = PatchAt(own.front());
        if (!patch) {
            return Out::Failure(patch.error);
        }
        BlendRim rim{other, {otherEdge}, spec.smoothness, 1.0, spec.otherFace};
        auto target = ChainOf(rim);
        if (!target) {
            return Out::Failure(target.error);
        }
        if (target.value.links.front().border.face.IsSame(own.front().face)) {
            return Out::Failure("Select an edge of another surface");
        }
        const Geom_BSplineSurface& before = *patch.value.surface;
        const bool closed = patch.value.closed;
        if (!spec.nearest && closed != target.value.closed) {
            return Out::Failure("One edge is closed and the other one is open. Use the nearest points instead");
        }
        // The places along the own edge, by length.
        const occ::handle<Geom_Curve> border = before.VIso(0.0);
        const GeomAdaptor_Curve borderCurve(border);
        const double borderLength = GCPnts_AbscissaPoint::Length(borderCurve);
        const auto partAt = [&](double u) { return GCPnts_AbscissaPoint::Length(borderCurve, 0.0, u) / borderLength; };
        const auto spread = [&](const Chain& chain) {
            double sum = 0.0;
            for (int i = 0; i <= 24; ++i) {
                const double u = i / 24.0;
                sum += chain.PointAt(partAt(u)).SquareDistance(border->Value(u));
            }
            return sum;
        };
        Chain& goal = target.value;
        if (!spec.nearest) {
            Chain best = goal;
            for (const bool turned : {false, true}) {
                Chain one = goal;
                if (turned) {
                    one.Turn();
                }
                double step = one.IsRound() ? 1.0 / 48.0 : 0.0;
                for (int i = 0; i < 48 && step > 0.0; ++i) {
                    Chain moved = one;
                    moved.shift = i * step;
                    if (spread(moved) < spread(best)) {
                        best = moved;
                    }
                }
                if (spread(one) < spread(best)) {
                    best = one;
                }
            }
            for (double step = 1.0 / 96.0; best.IsRound() && step > 1.0e-7; step *= 0.5) {
                for (const double way : {-step, step}) {
                    Chain moved = best;
                    moved.shift += way;
                    if (spread(moved) < spread(best)) {
                        best = moved;
                    }
                }
            }
            goal = best;
        }
        const Link& link = goal.links.front();
        double first = 0.0;
        double last = 0.0;
        const occ::handle<Geom_Curve> line = BRep_Tool::Curve(link.border.edge, first, last);
        std::string problem;
        const auto placeOn = [&](double u) -> std::optional<double> {
            if (!spec.nearest) {
                const double part = closed ? partAt(u - std::floor(u)) : partAt(u);
                return link.ParameterAt(goal.At(part, part).part);
            }
            const gp_Pnt at = border->Value(closed ? u - std::floor(u) : u);
            const GeomAPI_ProjectPointOnCurve near(at, line, first, last);
            double best = std::numeric_limits<double>::max();
            double place = first;
            if (near.NbPoints() > 0) {
                best = near.LowerDistance();
                place = near.LowerDistanceParameter();
            }
            for (const double end : {first, last}) {
                const double distance = line->Value(end).Distance(at);
                if (distance < best - 1.0e-7) {
                    gp_Pnt there;
                    gp_Vec run;
                    line->D1(end, there, run);
                    const gp_Vec way(there, at);
                    if (way.Magnitude() > kSewing && std::abs(way.Dot(run)) > 1.0e-3 * way.Magnitude() * run.Magnitude()) {
                        problem = "The other edge is too short for the nearest points. Use the whole edge instead";
                        return std::nullopt;
                    }
                    best = distance;
                    place = end;
                }
            }
            return place;
        };

        // The surface as it is, with enough poles to be bent.
        const int count = static_cast<int>(spec.smoothness) + 1;
        occ::handle<Geom_BSplineSurface> fine = occ::down_cast<Geom_BSplineSurface>(before.Copy());
        fine->IncreaseDegree(fine->UDegree(), std::max(fine->VDegree(), 2 * count - 1));
        if (spec.reach < 1.0) {
            fine->InsertVKnot(spec.reach, count, 1.0e-9, false);
        }
        const double reach = spec.reach < 1.0 ? spec.reach : 1.0;
        const auto shares = Shares(*fine, count, reach);
        if (static_cast<int>(shares.front().size()) != fine->NbVPoles()) {
            return Out::Failure(kFailure);
        }
        const auto curveAt = [&](double u) -> std::optional<Poles> {
            const double at = closed ? u - std::floor(u) : u;
            const occ::handle<Geom_BSplineCurve> across = occ::down_cast<Geom_BSplineCurve>(fine->UIso(at));
            Poles poles;
            for (int k = 1; k <= across->NbPoles(); ++k) {
                poles.push_back(across->Pole(k));
            }
            const auto parameter = placeOn(u);
            const auto point = parameter ? link.border.At(*parameter) : std::nullopt;
            if (!point) {
                return std::nullopt;
            }
            gp_Pnt start;
            std::array<gp_Vec, 3> have;
            across->D3(0.0, start, have[0], have[1], have[2]);
            std::vector<gp_Vec> change;
            if (spec.smoothness != Smoothness::Touching) {
                // Keeps its speed and its slant along the edge.
                const double slant = have[0].Dot(gp_Vec(point->along));
                const double rest = std::sqrt(std::max(0.0, have[0].SquareMagnitude() - slant * slant));
                const gp_Vec way = gp_Vec(point->along) * slant + gp_Vec(point->ahead) * rest;
                const auto want = point->spot.Follow(way, have[1], have[2]);
                for (int k = 0; k + 1 < count; ++k) {
                    change.push_back(want[static_cast<std::size_t>(k)] - have[static_cast<std::size_t>(k)]);
                }
            }
            const gp_Vec move(start, point->spot.at);
            const auto offsets = FirstPoles(gp_Pnt().Translated(move), change, fine->VDegree(), reach);
            for (std::size_t i = 0; i < offsets.size(); ++i) {
                for (std::size_t k = 0; k < poles.size(); ++k) {
                    poles[k].Translate(gp_Vec(gp_Pnt(), offsets[i]) * shares[i][k]);
                }
            }
            return poles;
        };
        AcrossKnots across;
        across.degree = fine->VDegree();
        across.values.clear();
        across.counts.clear();
        for (int k = 1; k <= fine->NbVKnots(); ++k) {
            across.values.push_back(fine->VKnot(k));
            across.counts.push_back(fine->VMultiplicity(k));
        }
        const auto made = Skin(curveAt, closed, across);
        if (made.IsNull()) {
            return Out::Failure(problem.empty() ? "The edges are too uneven to be matched" : problem);
        }
        TopoDS_Shape face = FaceFrom(made);
        if (face.IsNull()) {
            return Out::Failure(kFailure);
        }
        if (patch.value.turned != (own.front().face.Orientation() == TopAbs_REVERSED)) {
            face.Reverse();
        }
        std::vector<TopoDS_Shape> parts{face};
        const ShapeMap faces = SubShapes(body, TopAbs_FACE);
        for (int i = 1; i <= faces.Extent(); ++i) {
            if (!faces(i).IsSame(own.front().face)) {
                parts.push_back(faces(i));
            }
        }
        return Sewn(parts, kFailure);
    });
}

} // namespace spark3d::kernel
