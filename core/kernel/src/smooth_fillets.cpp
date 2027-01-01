#include "spark3d/kernel/smooth_fillets.hpp"

#include "rounding_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "time_limit.hpp"

#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BSplCLib.hxx>
#include <GProp_GProps.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <ShapeFix_Edge.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Iterator.hxx>
#include <math_Gauss.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace spark3d::kernel::rounding {

namespace {

constexpr double kFlatness = 0.8; // Longer arms of a smooth cross-section make it flatter at its ends
constexpr const char* kNoFit = "A rounding of this size does not fit here";

/// The faces of a shape that no face of the shape before became.
ShapeMap FreshFaces(const TopoDS_Shape& shape, const TopologyHistory& steps) {
    const ShapeMap all = SubShapes(shape, TopAbs_FACE);
    std::vector<bool> isOld(static_cast<std::size_t>(all.Extent()), false);
    for (const auto& images : steps.faces) {
        for (const int image : images) {
            isOld[static_cast<std::size_t>(image)] = true;
        }
    }
    ShapeMap fresh;
    for (int i = 1; i <= all.Extent(); ++i) {
        if (!isOld[static_cast<std::size_t>(i - 1)]) {
            fresh.Add(all.FindKey(i));
        }
    }
    return fresh;
}

/// A straight line in the parameters of a surface, for a curve that runs from `from` to `to`.
Handle(Geom2d_Curve) Straight(const gp_Pnt2d& start, const gp_Pnt2d& end, double from, double to) {
    NCollection_Array1<gp_Pnt2d> poles(1, 2);
    poles.SetValue(1, start);
    poles.SetValue(2, end);
    NCollection_Array1<double> knots(1, 2);
    knots.SetValue(1, from);
    knots.SetValue(2, to);
    NCollection_Array1<int> repeats(1, 2);
    repeats.Init(2);
    return new Geom2d_BSplineCurve(poles, knots, repeats, 1);
}

/// The face of a round fillet along one edge: an arc that runs along the edge.
struct Strip {
    TopoDS_Face face;
    Handle(Geom_Surface) round;
    bool isAcrossU = true;          // The arc runs along u
    std::array<double, 2> across{}; // Where the arc starts and ends
    std::array<double, 2> along{};
    std::array<Handle(ShapeAnalysis_Surface), 2> beside; // The surfaces that the arc starts and ends on
    Handle(Geom_BSplineSurface) smooth;
    double fit = kFit;          // The fillets of Open CASCADE between curved faces are not exact themselves
    std::vector<double> breaks; // Where the round surface is pieced together along the edge

    [[nodiscard]] gp_Pnt2d Place(double arc, double length) const {
        return isAcrossU ? gp_Pnt2d(arc, length) : gp_Pnt2d(length, arc);
    }
    [[nodiscard]] double Arc(const gp_Pnt2d& uv) const { return isAcrossU ? uv.X() : uv.Y(); }
    [[nodiscard]] double Length(const gp_Pnt2d& uv) const { return isAcrossU ? uv.Y() : uv.X(); }

    /// The cross-section that leaves both faces beside it with their tangent and their curvature.
    [[nodiscard]] bool SmoothSection(double length, double radius, Section& poles) const {
        std::array<gp_Pnt, 2> ends;
        std::array<gp_Vec, 2> ways;
        std::array<gp_Vec, 2> bends;
        for (std::size_t side = 0; side < 2; ++side) {
            const gp_Pnt2d uv = Place(across[side], length);
            ends[side] = round->Value(uv.X(), uv.Y());
        }
        for (std::size_t side = 0; side < 2; ++side) {
            // An arc lies in the plane of its ends and the normal of a face that it touches
            const gp_Vec inwards(ends[side], ends[1 - side]);
            const gp_Pnt2d on = beside[side]->ValueOfUV(ends[side], 1.0e-9);
            gp_Pnt foot;
            gp_Vec du;
            gp_Vec dv;
            gp_Vec duu;
            gp_Vec dvv;
            gp_Vec duv;
            beside[side]->Surface()->D2(on.X(), on.Y(), foot, du, dv, duu, dvv, duv);
            gp_Vec normal = du.Crossed(dv);
            if (normal.Magnitude() < 1.0e-12 || foot.Distance(ends[side]) > kNear) {
                return false;
            }
            normal.Normalize();
            ways[side] = inwards - normal * inwards.Dot(normal);
            if (ways[side].Magnitude() < 1.0e-12) {
                return false;
            }
            ways[side].Normalize();
            // The way in the parameters of the face beside, for its curvature that way
            const double uu = du.Dot(du);
            const double uv2 = du.Dot(dv);
            const double vv = dv.Dot(dv);
            const double a = (ways[side].Dot(du) * vv - ways[side].Dot(dv) * uv2) / (uu * vv - uv2 * uv2);
            const double b = (ways[side].Dot(dv) * uu - ways[side].Dot(du) * uv2) / (uu * vv - uv2 * uv2);
            bends[side] = normal * (duu * (a * a) + duv * (2.0 * a * b) + dvv * (b * b)).Dot(normal);
        }
        const double arm = kFlatness * radius * std::tan(0.25 * ways[0].Angle(ways[1].Reversed()));
        poles.assign(6, Pole{});
        for (std::size_t side = 0; side < 2; ++side) {
            const gp_XYZ start = ends[side].XYZ();
            const gp_XYZ step = ways[side].XYZ() * arm;
            poles[side == 0 ? 0 : 5].at = start;
            poles[side == 0 ? 1 : 4].at = start + step;
            poles[side == 0 ? 2 : 3].at = start + step * 2.0 + bends[side].XYZ() * (1.25 * arm * arm);
        }
        return true;
    }
};

/// Replaces the arcs of the fillet faces of a rounded body by smooth cross-sections.
class Smoother {
public:
    Smoother(const TopoDS_Shape& rounded, const ShapeMap& fresh, double radius) : rounded_(rounded), radius_(radius) {
        TopExp::MapShapesAndAncestors(rounded, TopAbs_EDGE, TopAbs_FACE, facesOf_);
        for (int i = 1; i <= fresh.Extent(); ++i) {
            Strip strip;
            if (!Describe(TopoDS::Face(fresh.FindKey(i)), fresh, strip)) {
                isPlain_ = false;
                return;
            }
            strips_.push_back(strip);
        }
    }

    /// False where fillets meet in a corner, or end in another way than on the faces beside the edge.
    [[nodiscard]] bool IsPlain() const { return isPlain_; }

    Out Run(TopologyHistory& steps) {
        for (Strip& strip : strips_) {
            const Strip& same = strip;
            const double radius = radius_;
            const auto swept =
                Swept([&same, radius](double length, Section& poles) { return same.SmoothSection(length, radius, poles); },
                      strip.along[0], strip.along[1], IsClosed(strip), {{6, 5, {strip.across[0], strip.across[1]}}}, strip.fit,
                      strip.breaks);
            if (swept.empty()) {
                return Out::Failure(kNoFit);
            }
            strip.smooth = swept.front();
            if (!strip.isAcrossU) {
                strip.smooth->ExchangeUV();
            }
        }
        BRepTools_ReShape reshape;
        const BRep_Builder builder;
        for (const Strip& strip : strips_) {
            TopoDS_Face face;
            builder.MakeFace(face, strip.smooth, strip.fit);
            for (TopoDS_Iterator wires(strip.face); wires.More(); wires.Next()) {
                TopoDS_Wire wire;
                builder.MakeWire(wire);
                for (TopoDS_Iterator edges(wires.Value()); edges.More(); edges.Next()) {
                    const TopoDS_Edge old = TopoDS::Edge(edges.Value());
                    TopoDS_Edge now;
                    if (!Follow(strip, old, now)) {
                        return Out::Failure(kNoFit);
                    }
                    builder.Add(wire, now);
                }
                wire.Closed(true);
                builder.Add(face, wire.Oriented(wires.Value().Orientation()));
            }
            reshape.Replace(strip.face, face);
        }
        for (const auto& crossing : crossings_) {
            reshape.Replace(crossing.first, crossing.second);
        }
        const TopoDS_Shape result = reshape.Apply(rounded_);
        // The new ends of the fillets lie on the faces that the fillets end on
        FacesOfEdges facesNow;
        TopExp::MapShapesAndAncestors(result, TopAbs_EDGE, TopAbs_FACE, facesNow);
        for (const auto& crossing : crossings_) {
            const TopoDS_Edge& edge = crossing.second;
            for (const TopoDS_Shape& face : facesNow.FindFromKey(edge)) {
                ShapeFix_Edge().FixAddPCurve(edge, TopoDS::Face(face), false, kNear);
            }
            BRepLib::SameParameter(edge, kFit);
            if (BRep_Tool::Tolerance(edge) > 1.0e-3 * radius_) {
                return Out::Failure(kNoFit);
            }
        }
        BRepLib::UpdateTolerances(result);
        steps = Followed(rounded_, result, [&](const TopoDS_Shape& shape) {
            ShapeList now;
            now.Append(reshape.Apply(shape));
            return now;
        });
        return Checked(result, kNoFit);
    }

    /// The area of the fillet faces.
    [[nodiscard]] double Area() const {
        double area = 0.0;
        for (const Strip& strip : strips_) {
            GProp_GProps props;
            BRepGProp::SurfaceProperties(strip.face, props);
            area += props.Mass();
        }
        return area;
    }

private:
    [[nodiscard]] static bool IsClosed(const Strip& strip) {
        for (TopExp_Explorer it(strip.face, TopAbs_EDGE); it.More(); it.Next()) {
            if (BRep_Tool::IsClosed(TopoDS::Edge(it.Current()), strip.face)) {
                return true;
            }
        }
        return false;
    }

    /// The face on the other side of an edge of a face. Null at a seam.
    [[nodiscard]] TopoDS_Face Beyond(const TopoDS_Edge& edge, const TopoDS_Face& face) const {
        for (const TopoDS_Shape& other : facesOf_.FindFromKey(edge)) {
            if (!other.IsSame(face)) {
                return TopoDS::Face(other);
            }
        }
        return {};
    }

    [[nodiscard]] static gp_Dir NormalAt(const TopoDS_Edge& edge, const TopoDS_Face& face, double at) {
        double from = 0.0;
        double to = 0.0;
        const gp_Pnt2d uv = BRep_Tool::CurveOnSurface(edge, face, from, to)->Value(at);
        gp_Pnt point;
        gp_Vec alongU;
        gp_Vec alongV;
        BRep_Tool::Surface(face)->D1(uv.X(), uv.Y(), point, alongU, alongV);
        return alongU.Crossed(alongV);
    }

    /// Finds the two lines where a fillet face touches the faces beside it, and which way its arc runs.
    bool Describe(const TopoDS_Face& face, const ShapeMap& fresh, Strip& strip) const {
        strip.face = TopoDS::Face(face.Oriented(TopAbs_FORWARD)); // So that a seam has its two sides in a fixed order
        strip.round = BRep_Tool::Surface(face);
        std::array<double, 4> bounds{};
        BRepTools::UVBounds(face, bounds[0], bounds[1], bounds[2], bounds[3]);
        std::array<std::array<TopoDS_Face, 2>, 2> touched; // For an arc along u and along v, at its start and end
        for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
            const TopoDS_Edge edge = TopoDS::Edge(it.Current());
            const TopoDS_Face other = Beyond(edge, face);
            if (BRep_Tool::Degenerated(edge)) {
                return false;
            }
            if (other.IsNull() || fresh.Contains(other)) {
                continue;
            }
            double from = 0.0;
            double to = 0.0;
            const Handle(Geom2d_Curve) line = BRep_Tool::CurveOnSurface(edge, face, from, to);
            const double middle = 0.5 * (from + to);
            if (!NormalAt(edge, face, middle).IsParallel(NormalAt(edge, other, middle), 1.0e-2)) {
                continue;
            }
            for (std::size_t way = 0; way < 2; ++way) {
                const auto value = [&](double at) { return way == 0 ? line->Value(at).X() : line->Value(at).Y(); };
                const double size = bounds[2 * way + 1] - bounds[2 * way];
                for (std::size_t side = 0; side < 2; ++side) {
                    const double level = bounds[2 * way + side];
                    if (std::abs(value(from) - level) + std::abs(value(middle) - level) + std::abs(value(to) - level) <
                        1.0e-6 * size) {
                        if (!touched[way][side].IsNull()) {
                            return false;
                        }
                        touched[way][side] = other;
                        strip.fit = std::max(strip.fit, 0.25 * BRep_Tool::Tolerance(edge));
                    }
                }
            }
        }
        const bool isAlongU = !touched[0][0].IsNull() && !touched[0][1].IsNull();
        const bool isAlongV = !touched[1][0].IsNull() && !touched[1][1].IsNull();
        if (isAlongU == isAlongV) {
            return false;
        }
        strip.isAcrossU = isAlongU;
        const std::size_t way = isAlongU ? 0 : 1;
        strip.across = {bounds[2 * way], bounds[2 * way + 1]};
        strip.along = {bounds[2 - 2 * way], bounds[3 - 2 * way]};
        for (std::size_t side = 0; side < 2; ++side) {
            strip.beside[side] = new ShapeAnalysis_Surface(BRep_Tool::Surface(touched[way][side]));
        }
        if (const Handle(Geom_BSplineSurface) pieced = Handle(Geom_BSplineSurface)::DownCast(strip.round); !pieced.IsNull()) {
            const NCollection_Array1<double>& knots = isAlongU ? pieced->VKnots() : pieced->UKnots();
            strip.breaks.assign(knots.begin(), knots.end());
        }
        return true;
    }

    [[nodiscard]] const Strip* StripOf(const TopoDS_Face& face) const {
        const auto found =
            std::find_if(strips_.begin(), strips_.end(), [&](const Strip& strip) { return strip.face.IsSame(face); });
        return found == strips_.end() ? nullptr : &*found;
    }

    /// What an edge of a fillet face is in the smooth face. The lines along the fillet stay, its ends change.
    bool Follow(const Strip& strip, const TopoDS_Edge& old, TopoDS_Edge& now) {
        const BRep_Builder builder;
        const TopoDS_Edge forward = TopoDS::Edge(old.Oriented(TopAbs_FORWARD));
        double from = 0.0;
        double to = 0.0;
        const Handle(Geom2d_Curve) line = BRep_Tool::CurveOnSurface(forward, strip.face, from, to);
        const gp_Pnt2d start = line->Value(from);
        const gp_Pnt2d end = line->Value(to);
        const TopoDS_Face other = Beyond(old, strip.face);
        const double width = strip.across[1] - strip.across[0];
        if (std::abs(strip.Arc(start) - strip.Arc(end)) < 1.0e-6 * width && !other.IsNull() && StripOf(other) == nullptr) {
            builder.UpdateEdge(old, line, strip.smooth, TopLoc_Location(), BRep_Tool::Tolerance(old));
            now = old;
            return true;
        }
        const bool isSame = strip.Arc(start) < strip.Arc(end); // The new edge runs along the arc
        const bool isLevel = std::abs(strip.Length(start) - strip.Length(end)) < 1.0e-9 * (1.0 + std::abs(strip.Length(start)));
        const auto same = [&](const std::pair<TopoDS_Edge, TopoDS_Edge>& crossing) { return crossing.first.IsSame(forward); };
        if (std::none_of(crossings_.begin(), crossings_.end(), same)) {
            TopoDS_Vertex first;
            TopoDS_Vertex last;
            TopExp::Vertices(forward, first, last);
            Handle(Geom_Curve) curve;
            Handle(Geom2d_Curve) trace;
            const Strip* next = other.IsNull() ? nullptr : StripOf(other);
            Handle(Geom2d_Curve) traceBeyond;
            if (isLevel) {
                curve = strip.isAcrossU ? strip.smooth->VIso(strip.Length(start)) : strip.smooth->UIso(strip.Length(start));
            } else if (other.IsNull() || !Cut(strip, isSame ? start : end, isSame ? end : start,
                                              next != nullptr ? Handle(Geom_Surface)(next->smooth) : BRep_Tool::Surface(other),
                                              curve, trace, traceBeyond)) {
                return false;
            }
            TopoDS_Edge edge;
            builder.MakeEdge(edge, curve, kFit);
            builder.Range(edge, strip.across[0], strip.across[1]);
            builder.Add(edge, (isSame ? first : last).Oriented(TopAbs_FORWARD));
            builder.Add(edge, (isSame ? last : first).Oriented(TopAbs_REVERSED));
            if (!trace.IsNull()) {
                builder.UpdateEdge(edge, trace, strip.smooth, TopLoc_Location(), kFit);
            }
            if (!isLevel && next != nullptr) {
                builder.UpdateEdge(edge, traceBeyond, next->smooth, TopLoc_Location(), kFit);
            }
            crossings_.emplace_back(forward, isSame ? edge : TopoDS::Edge(edge.Reversed()));
        }
        const TopoDS_Edge shared = std::find_if(crossings_.begin(), crossings_.end(), same)->second;
        const TopoDS_Edge edge = TopoDS::Edge(shared.Oriented(TopAbs_FORWARD));
        if (isLevel) {
            const auto level = [&](const Handle(Geom2d_Curve)& before) {
                const gp_Pnt2d a = before->Value(from);
                const gp_Pnt2d b = before->Value(to);
                return Straight(isSame ? a : b, isSame ? b : a, strip.across[0], strip.across[1]);
            };
            if (BRep_Tool::IsClosed(old, strip.face)) {
                const Handle(Geom2d_Curve) back =
                    BRep_Tool::CurveOnSurface(TopoDS::Edge(forward.Reversed()), strip.face, from, to);
                builder.UpdateEdge(edge, level(isSame ? line : back), level(isSame ? back : line), strip.smooth,
                                   TopLoc_Location(), kFit);
            } else {
                builder.UpdateEdge(edge, level(line), strip.smooth, TopLoc_Location(), kFit);
            }
        }
        now = old.Orientation() == TopAbs_FORWARD ? shared : TopoDS::Edge(shared.Reversed());
        return true;
    }

    /// Where the smooth surface of a fillet meets the surface that the fillet ends on, from one line beside
    /// the fillet to the other one. That is a face of the body, or the next fillet at a corner.
    static bool Cut(const Strip& strip, const gp_Pnt2d& start, const gp_Pnt2d& end, const Handle(Geom_Surface)& onto,
                    Handle(Geom_Curve)& curve, Handle(Geom2d_Curve)& trace, Handle(Geom2d_Curve)& traceOnto) {
        constexpr int kSteps = 64;
        const Handle(ShapeAnalysis_Surface) target = new ShapeAnalysis_Surface(onto);
        Handle(NCollection_HArray1<gp_Pnt>) points = new NCollection_HArray1<gp_Pnt>(1, kSteps + 1);
        Handle(NCollection_HArray1<gp_Pnt2d>) places = new NCollection_HArray1<gp_Pnt2d>(1, kSteps + 1);
        Handle(NCollection_HArray1<gp_Pnt2d>) placesOnto = new NCollection_HArray1<gp_Pnt2d>(1, kSteps + 1);
        Handle(NCollection_HArray1<double>) at = new NCollection_HArray1<double>(1, kSteps + 1);
        // How far the smooth surface lies off the other one at a place, along the normal there
        gp_Pnt2d foot;
        bool hasFoot = false;
        const auto height = [&](double arc, double length) {
            const gp_Pnt2d uv = strip.Place(arc, length);
            const gp_Pnt point = strip.smooth->Value(uv.X(), uv.Y());
            foot = hasFoot ? target->NextValueOfUV(foot, point, 1.0e-9) : target->ValueOfUV(point, 1.0e-9);
            hasFoot = true;
            gp_Pnt on;
            gp_Vec alongU;
            gp_Vec alongV;
            onto->D1(foot.X(), foot.Y(), on, alongU, alongV);
            const gp_Vec normal = alongU.Crossed(alongV);
            return normal.Magnitude() < 1.0e-12 ? on.Distance(point) : gp_Vec(on, point).Dot(normal.Normalized());
        };
        for (int i = 0; i <= kSteps; ++i) {
            const double share = static_cast<double>(i) / kSteps;
            const double arc = strip.across[0] + (strip.across[1] - strip.across[0]) * share;
            double length = strip.Length(start) + (strip.Length(end) - strip.Length(start)) * share;
            double before = length + 1.0e-3 * (strip.along[1] - strip.along[0]);
            double heightBefore = i > 0 && i < kSteps ? height(arc, before) : 0.0;
            for (int turn = 0; turn < 50 && i > 0 && i < kSteps; ++turn) {
                const double heightNow = height(arc, length);
                if (std::abs(heightNow) < 1.0e-12 || heightNow == heightBefore) {
                    break;
                }
                const double next = length - heightNow * (length - before) / (heightNow - heightBefore);
                before = length;
                heightBefore = heightNow;
                length = next;
            }
            if (std::abs(height(arc, length)) > kFit) {
                return false;
            }
            const gp_Pnt2d uv = strip.Place(arc, length);
            at->SetValue(i + 1, arc);
            places->SetValue(i + 1, uv);
            points->SetValue(i + 1, strip.smooth->Value(uv.X(), uv.Y()));
            placesOnto->SetValue(i + 1, foot);
        }
        GeomAPI_Interpolate line(points, at, false, 1.0e-12);
        Geom2dAPI_Interpolate flat(places, at, false, 1.0e-12);
        Geom2dAPI_Interpolate flatOnto(placesOnto, at, false, 1.0e-12);
        line.Perform();
        flat.Perform();
        flatOnto.Perform();
        if (!line.IsDone() || !flat.IsDone() || !flatOnto.IsDone()) {
            return false;
        }
        curve = line.Curve();
        trace = flat.Curve();
        traceOnto = flatOnto.Curve();
        return true;
    }

    TopoDS_Shape rounded_;
    double radius_;
    bool isPlain_ = true;
    FacesOfEdges facesOf_;
    std::vector<Strip> strips_;
    std::vector<std::pair<TopoDS_Edge, TopoDS_Edge>> crossings_; // An end of a fillet face, before and now
};

} // namespace

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

/// Every knot as often as it counts. Around a closed curve of the length `turn`, some before and after it too.
static std::vector<double> AllKnots(const std::vector<double>& knots, const std::vector<int>& repeats, int degree, bool isPeriodic,
                                    double turn) {
    std::vector<double> all;
    for (int i = 0; i < degree && isPeriodic; ++i) {
        all.push_back(knots[knots.size() - 1 - static_cast<std::size_t>(degree - i)] - turn);
    }
    for (std::size_t i = 0; i < knots.size(); ++i) {
        all.insert(all.end(), static_cast<std::size_t>(repeats[i]), knots[i]);
    }
    for (int i = 1; i <= degree && isPeriodic; ++i) {
        all.push_back(knots[static_cast<std::size_t>(i)] + turn);
    }
    return all;
}

/// How far the surfaces are from the sections between the places they go through. It stops above `fit`.
static std::optional<double> FarthestFrom(const SectionAt& section, const std::vector<Handle(Geom_BSplineSurface)>& surfaces,
                                          const std::vector<double>& at, double to, double fit) {
    double worst = 0.0;
    Section between;
    for (std::size_t i = 0; i < at.size() && worst <= fit; ++i) {
        const double middle = 0.5 * (at[i] + (i + 1 < at.size() ? at[i + 1] : to));
        if (!section(middle, between)) {
            return std::nullopt;
        }
        std::size_t row = 0;
        for (const Handle(Geom_BSplineSurface) & surface : surfaces) {
            const Handle(Geom_BSplineCurve) fitted = Handle(Geom_BSplineCurve)::DownCast(surface->VIso(middle));
            for (int k = 1; k <= fitted->NbPoles(); ++k, ++row) {
                worst = std::max(worst, fitted->Pole(k).XYZ().Subtracted(between[row].at).Modulus());
            }
        }
    }
    return worst;
}

std::vector<Handle(Geom_BSplineSurface)> Swept(const SectionAt& section, double from, double to, bool closed,
                                               const std::vector<Across>& curves, double fit,
                                               std::vector<double> breaks) {
    breaks.erase(std::remove_if(breaks.begin(), breaks.end(),
                                [&](double at) { return at - from < 1.0e-9 * (to - from) || to - at < 1.0e-9 * (to - from); }),
                 breaks.end());
    const bool isPeriodic = closed && breaks.empty();
    breaks.insert(breaks.begin(), from);
    breaks.push_back(to);
    for (int spans = isPeriodic ? 8 : 1; spans <= 256; spans *= 2) {
        const int degree = spans == 1 && breaks.size() == 2 ? 1 : 7; // What is straight along v stays that simple
        std::vector<double> knots;
        std::vector<int> repeats;
        for (std::size_t part = 0; part + 1 < breaks.size(); ++part) {
            for (int i = 0; i < spans; ++i) {
                knots.push_back(breaks[part] + (breaks[part + 1] - breaks[part]) * i / spans);
                repeats.push_back(i > 0 || isPeriodic ? 1 : part == 0 ? degree + 1
                                                                      : degree - 1);
            }
        }
        knots.push_back(to);
        repeats.push_back(isPeriodic ? 1 : degree + 1);
        const std::vector<double> all = AllKnots(knots, repeats, degree, isPeriodic, to - from);
        const int count = isPeriodic ? static_cast<int>(knots.size()) - 1 : static_cast<int>(all.size()) - degree - 1;
        const NCollection_Array1<double> flat(all.front(), 1, static_cast<int>(all.size())); // Reads `all`
        std::vector<double> at;
        for (int i = 1; i <= count; ++i) {
            double sum = 0.0;
            for (int k = 1; k <= degree; ++k) {
                sum += flat.Value(i + k);
            }
            at.push_back(isPeriodic ? knots[static_cast<std::size_t>(i - 1)] : i == 1   ? from
                                                                           : i == count ? to
                                                                                        : sum / degree);
        }
        math_Matrix basis(1, count, 1, count, 0.0);
        std::vector<Section> sections(at.size());
        for (int i = 1; i <= count; ++i) {
            int first = 0;
            math_Matrix values(1, 1, 1, degree + 1);
            BSplCLib::EvalBsplineBasis(0, degree + 1, flat, at[static_cast<std::size_t>(i - 1)], first, values);
            for (int k = 0; k <= degree; ++k) {
                basis(i, (first + k - 1) % count + 1) += values(1, k + 1);
            }
            if (!section(at[static_cast<std::size_t>(i - 1)], sections[static_cast<std::size_t>(i - 1)])) {
                return {};
            }
        }
        const math_Gauss solver(basis);
        if (!solver.IsDone()) {
            return {};
        }
        NCollection_Array1<double> along(1, static_cast<int>(knots.size()));
        NCollection_Array1<int> alongRepeats(1, along.Length());
        for (int i = 1; i <= along.Length(); ++i) {
            along.SetValue(i, knots[static_cast<std::size_t>(i - 1)]);
            alongRepeats.SetValue(i, repeats[static_cast<std::size_t>(i - 1)]);
        }
        std::vector<Handle(Geom_BSplineSurface)> surfaces;
        std::size_t row = 0;
        for (const Across& curve : curves) {
            NCollection_Array2<gp_Pnt> poles(1, curve.count, 1, count);
            NCollection_Array2<double> weights(1, curve.count, 1, count);
            for (int k = 1; k <= curve.count; ++k, ++row) {
                std::array<math_Vector, 4> found{math_Vector(1, count), math_Vector(1, count), math_Vector(1, count),
                                                 math_Vector(1, count)};
                for (std::size_t part = 0; part < 4; ++part) { // The pole times its weight, and the weight
                    math_Vector values(1, count);
                    for (int i = 1; i <= count; ++i) {
                        const Pole& pole = sections[static_cast<std::size_t>(i - 1)][row];
                        values(i) = part == 3 ? pole.weight : pole.at.Coord(static_cast<int>(part) + 1) * pole.weight;
                    }
                    solver.Solve(values, found[part]);
                }
                for (int i = 1; i <= count; ++i) {
                    weights.SetValue(k, i, found[3](i));
                    poles.SetValue(k, i, gp_Pnt(found[0](i), found[1](i), found[2](i)).XYZ() / found[3](i));
                }
            }
            NCollection_Array1<double> across(1, static_cast<int>(curve.knots.size()));
            NCollection_Array1<int> acrossRepeats(1, across.Length());
            for (int i = 1; i <= across.Length(); ++i) {
                across.SetValue(i, curve.knots[static_cast<std::size_t>(i - 1)]);
                acrossRepeats.SetValue(i, i == 1 || i == across.Length() ? curve.degree + 1 : curve.degree);
            }
            surfaces.push_back(new Geom_BSplineSurface(poles, weights, across, along, acrossRepeats, alongRepeats, curve.degree,
                                                       degree, false, isPeriodic));
        }
        const auto worst = FarthestFrom(section, surfaces, at, to, fit);
        if (!worst) {
            return {};
        }
        if (*worst <= fit) {
            return surfaces;
        }
    }
    return {};
}

} // namespace spark3d::kernel::rounding

namespace spark3d::kernel {

using namespace rounding;

Result<Shape> SmoothFilletEdges(const Shape& solid, const std::vector<int>& edgeIndices, double radius,
                                TopologyHistory* history) {
    const TopoDS_Shape& body = UnwrapShape(solid);
    const int edgeCount = SubShapes(body, TopAbs_EDGE).Extent();
    if (SubShapes(body, TopAbs_SOLID).IsEmpty() || edgeIndices.empty() ||
        std::any_of(edgeIndices.begin(), edgeIndices.end(), [&](int index) { return index < 0 || index >= edgeCount; })) {
        return Out::Failure("Select edges of a solid body to round");
    }
    if (!(radius > kNear)) {
        return Out::Failure("The radius must be more than 0");
    }
    TopologyHistory rounding;
    const Out rounded = KernelAdapter::FilletEdges(solid, edgeIndices, radius, &rounding);
    if (!rounded) {
        return Out::Failure(kNoFit);
    }
    return Guarded(kNoFit, [&]() -> Out {
        const TopoDS_Shape& round = UnwrapShape(rounded.value);
        const ShapeMap fresh = FreshFaces(round, rounding);
        Smoother smoother(round, fresh, radius);
        if (!smoother.IsPlain()) {
            return Out::Failure("A smooth fillet cannot go around a corner where three of its edges meet, or end "
                                "inside a face. Select edges that do not meet there, or use a round fillet");
        }
        TopologyHistory smoothing;
        const Out smooth = smoother.Run(smoothing);
        if (!smooth) {
            return smooth;
        }
        // A smooth fillet lies a little further out than the round one, towards the edge
        const double moved = std::abs(VolumeOf(UnwrapShape(smooth.value)) - VolumeOf(round));
        if (moved > 0.25 * radius * smoother.Area()) {
            return Out::Failure(kNoFit);
        }
        if (history != nullptr) {
            *history = JoinHistories(rounding, smoothing);
        }
        return smooth;
    });
}

} // namespace spark3d::kernel
