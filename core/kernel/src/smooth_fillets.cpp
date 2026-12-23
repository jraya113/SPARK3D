#include "spark3d/kernel/smooth_fillets.hpp"

#include "solid_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BOPAlgo_BuilderSolid.hxx>
#include <BOPAlgo_MakerVolume.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepClass3d_SolidExplorer.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRepTools_History.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <BSplCLib.hxx>
#include <Bnd_Box.hxx>
#include <Bnd_Box2d.hxx>
#include <GProp_GProps.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_BoundedSurface.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_ElementarySurface.hxx>
#include <Geom_Line.hxx>
#include <Geom_SurfaceOfLinearExtrusion.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <Message_ProgressIndicator.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <NCollection_Map.hxx>
#include <ShapeAnalysis_Surface.hxx>
#include <ShapeFix_Edge.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS_Iterator.hxx>
#include <gce_MakeCirc.hxx>
#include <math_Gauss.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
using ShapeList = NCollection_List<TopoDS_Shape>;
using FacesOfEdges = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;

constexpr double kFit = 5.0e-8;   // How far a fitted surface may lie from its cross-sections
constexpr double kFlatness = 0.8; // Longer arms of a smooth cross-section make it flatter at its ends
constexpr const char* kNoFit = "A rounding of this size does not fit here";

struct Pole {
    gp_XYZ at;
    double weight = 1.0;
};
using Section = std::vector<Pole>;
/// The poles of the cross-section at a place along a surface. False where there is none.
using SectionAt = std::function<bool(double, Section&)>;

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

/// Where the faces and edges of a shape are in a later one. `now` says what each of them became.
template <typename Now> TopologyHistory Followed(const TopoDS_Shape& before, const TopoDS_Shape& after, const Now& now) {
    TopologyHistory steps;
    for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE}) {
        const ShapeMap from = SubShapes(before, type);
        const ShapeMap to = SubShapes(after, type);
        for (int i = 1; i <= from.Extent(); ++i) {
            std::vector<int>& images = (type == TopAbs_FACE ? steps.faces : steps.edges).emplace_back();
            for (const TopoDS_Shape& image : now(from.FindKey(i))) {
                if (const int index = to.FindIndex(image); index > 0) {
                    images.push_back(index - 1);
                }
            }
            std::sort(images.begin(), images.end());
            images.erase(std::unique(images.begin(), images.end()), images.end());
        }
    }
    return steps;
}

/// What a face or an edge is after a step. Nothing when it is gone.
ShapeList NowOf(const BRepTools_History& step, const TopoDS_Shape& shape) {
    ShapeList now = step.Modified(shape);
    if (now.IsEmpty() && !step.IsRemoved(shape)) {
        now.Append(shape);
    }
    return now;
}

/// Whether a cell of space lies in a body, by a place just inside one of its faces.
bool LiesIn(const TopoDS_Shape& body, const TopoDS_Shape& cell, double depth) {
    for (TopExp_Explorer it(cell, TopAbs_FACE); it.More(); it.Next()) {
        gp_Pnt at;
        gp_Vec alongU;
        gp_Vec alongV;
        double u = 0.0;
        double v = 0.0;
        double parameter = 0.5; // Halfway between two edges of the face
        if (BRepClass3d_SolidExplorer::FindAPointInTheFace(TopoDS::Face(it.Current()), at, u, v, parameter, alongU, alongV)) {
            const gp_Vec inwards =
                alongU.Crossed(alongV).Normalized() * (it.Current().Orientation() == TopAbs_REVERSED ? depth : -depth);
            return BRepClass3d_SolidClassifier(body, at.Translated(inwards), 1.0e-7).State() == TopAbs_IN;
        }
    }
    return false;
}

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

/// A curve that poles of a cross-section make, one after the other.
struct Across {
    int count = 0;
    int degree = 0;
    std::vector<double> knots;
};

/// The surfaces that follow cross-sections between two places along v. Each cross-section is the poles of
/// the curves of `curves`. A closed surface comes back to its start at `to`. The surfaces go through the
/// cross-sections at as many places as it takes to follow all others to within `fit`. At `breaks` the
/// cross-sections change their course less evenly than elsewhere.
std::vector<Handle(Geom_BSplineSurface)> Swept(const SectionAt& section, double from, double to, bool closed,
                                               const std::vector<Across>& curves, double fit = kFit,
                                               std::vector<double> breaks = {}) {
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
                repeats.push_back(i > 0 || isPeriodic ? 1 : part == 0 ? degree + 1 : degree - 1);
            }
        }
        knots.push_back(to);
        repeats.push_back(isPeriodic ? 1 : degree + 1);
        // Every knot as often as it counts, and the places that the surface goes through
        std::vector<double> all;
        for (int i = 0; i < degree && isPeriodic; ++i) {
            all.push_back(knots[knots.size() - 1 - static_cast<std::size_t>(degree - i)] - (to - from));
        }
        for (std::size_t i = 0; i < knots.size(); ++i) {
            all.insert(all.end(), static_cast<std::size_t>(repeats[i]), knots[i]);
        }
        for (int i = 1; i <= degree && isPeriodic; ++i) {
            all.push_back(knots[static_cast<std::size_t>(i)] + (to - from));
        }
        const int count = isPeriodic ? static_cast<int>(knots.size()) - 1 : static_cast<int>(all.size()) - degree - 1;
        NCollection_Array1<double> flat(1, static_cast<int>(all.size()));
        for (int i = 1; i <= flat.Length(); ++i) {
            flat.SetValue(i, all[static_cast<std::size_t>(i - 1)]);
        }
        std::vector<double> at;
        for (int i = 1; i <= count; ++i) {
            double sum = 0.0;
            for (int k = 1; k <= degree; ++k) {
                sum += flat.Value(i + k);
            }
            at.push_back(isPeriodic ? knots[static_cast<std::size_t>(i - 1)] : i == 1 ? from : i == count ? to : sum / degree);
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
        double worst = 0.0;
        Section between;
        for (std::size_t i = 0; i < at.size() && worst <= fit; ++i) {
            const double middle = 0.5 * (at[i] + (i + 1 < at.size() ? at[i + 1] : to));
            if (!section(middle, between)) {
                return {};
            }
            row = 0;
            for (const Handle(Geom_BSplineSurface)& surface : surfaces) {
                const Handle(Geom_BSplineCurve) fitted = Handle(Geom_BSplineCurve)::DownCast(surface->VIso(middle));
                for (int k = 1; k <= fitted->NbPoles(); ++k, ++row) {
                    worst = std::max(worst, fitted->Pole(k).XYZ().Subtracted(between[row].at).Modulus());
                }
            }
        }
        if (worst <= fit) {
            return surfaces;
        }
    }
    return {};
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

namespace {

constexpr const char* kNoRound = "No rounding fits between these sides that touches the middle faces";
constexpr const char* kNoSides = "Select faces of the body for the two sides and other faces between them for the middle";

/// Stops a step of Open CASCADE that takes too long.
class Patience : public Message_ProgressIndicator {
public:
    bool UserBreak() override { return std::chrono::steady_clock::now() > end_; }

protected:
    void Show(const Message_ProgressScope&, const bool) override {}

private:
    std::chrono::steady_clock::time_point end_ = std::chrono::steady_clock::now() + std::chrono::seconds(20);
};

/// The faces of one side of a full round fillet, or its middle.
struct Wall {
    std::vector<TopoDS_Face> faces;
    std::vector<Handle(ShapeAnalysis_Surface)> surfaces;

    /// The place of the wall nearest to a point, and the direction out of the body there.
    bool Touch(const gp_Pnt& from, gp_Pnt& foot, gp_Vec& outwards) const {
        double best = -1.0;
        for (std::size_t i = 0; i < faces.size(); ++i) {
            const gp_Pnt2d uv = surfaces[i]->ValueOfUV(from, 1.0e-9);
            gp_Pnt at;
            gp_Vec alongU;
            gp_Vec alongV;
            surfaces[i]->Surface()->D1(uv.X(), uv.Y(), at, alongU, alongV);
            const gp_Vec normal = alongU.Crossed(alongV);
            // A face that the place lies off counts only if there is no other
            const bool isOff = faces.size() > 1 && BRepClass_FaceClassifier(faces[i], uv, kNear).State() == TopAbs_OUT;
            const double distance = at.Distance(from) + (isOff ? 1.0e9 : 0.0);
            if (normal.Magnitude() > 1.0e-12 && (best < 0.0 || distance < best)) {
                best = distance;
                foot = at;
                outwards = normal.Normalized() * (faces[i].Orientation() == TopAbs_REVERSED ? -1.0 : 1.0);
            }
        }
        return best >= 0.0;
    }
};

/// A ball that touches both sides and the middle, and the arc of it between the sides.
struct Ball {
    gp_Pnt center;
    double radius = 0.0;
    std::array<gp_Pnt, 3> feet; // On the first side, the middle and the second side
    gp_Ax2 ring;                // Its x axis points to the first side, and the arc turns around its z axis
    double ringRadius = 0.0;
    double turn = 0.0;

    /// Moves the ball until it touches the three walls with its centre in the plane through `on` across `along`.
    /// `sign` is -1 for a ball inside the body.
    bool Roll(const std::array<Wall, 3>& walls, double sign, const gp_Pnt& on, const gp_Vec& along) {
        for (int turnCount = 0; turnCount < 60; ++turnCount) {
            math_Matrix slopes(1, 4, 1, 4, 0.0);
            math_Vector rest(1, 4);
            for (int i = 0; i < 3; ++i) {
                gp_Vec outwards;
                if (!walls[static_cast<std::size_t>(i)].Touch(center, feet[static_cast<std::size_t>(i)], outwards)) {
                    return false;
                }
                rest(i + 1) = gp_Vec(feet[static_cast<std::size_t>(i)], center).Dot(outwards) - sign * radius;
                for (int k = 1; k <= 3; ++k) {
                    slopes(i + 1, k) = outwards.Coord(k);
                }
                slopes(i + 1, 4) = -sign;
            }
            for (int k = 1; k <= 3; ++k) {
                slopes(4, k) = along.Coord(k);
            }
            rest(4) = gp_Vec(on, center).Dot(along);
            if (rest.Norm() < 1.0e-11 * (1.0 + radius)) {
                return radius > kNear && Ring();
            }
            const math_Gauss solver(slopes);
            if (!solver.IsDone()) {
                return false;
            }
            math_Vector step(1, 4);
            solver.Solve(rest, step);
            center.SetXYZ(center.XYZ() - gp_XYZ(step(1), step(2), step(3)));
            radius -= step(4);
        }
        return false;
    }

    /// The poles of the arc: two pieces of a circle.
    [[nodiscard]] Section Poles() const {
        const double weight = std::cos(0.25 * turn);
        Section poles;
        for (int i = 0; i < 5; ++i) {
            const double reach = ringRadius / (i % 2 == 1 ? weight : 1.0);
            const double angle = 0.25 * turn * i;
            const gp_XYZ at = ring.Location().XYZ() + ring.XDirection().XYZ() * (reach * std::cos(angle)) +
                              ring.YDirection().XYZ() * (reach * std::sin(angle));
            poles.push_back({at, i % 2 == 1 ? weight : 1.0});
        }
        return poles;
    }

private:
    /// The circle through the three places where the ball touches.
    bool Ring() {
        if (gp_Vec(feet[0], feet[1]).Crossed(gp_Vec(feet[0], feet[2])).Magnitude() < 1.0e-9 * radius * radius) {
            return false;
        }
        const gp_Circ circle = gce_MakeCirc(feet[0], feet[1], feet[2]).Value();
        const gp_Vec start(circle.Location(), feet[0]);
        gp_Dir axis = circle.Axis().Direction();
        if (gp_Vec(circle.Location(), feet[1]).Dot(gp_Vec(axis).Crossed(start)) < 0.0) {
            axis.Reverse();
        }
        ring = gp_Ax2(circle.Location(), axis, start);
        ringRadius = circle.Radius();
        turn = start.AngleWithRef(gp_Vec(circle.Location(), feet[2]), axis);
        turn += turn < 0.0 ? 2.0 * std::numbers::pi : 0.0;
        return true;
    }
};

/// The face of a cylinder, a cone or a torus if the arcs of the balls lie on one. `past` is how far it goes on
/// before the first and after the last of them. `strips` stand on both sides along the lines where it touches them.
TopoDS_Face ExactRounding(const std::vector<Ball>& balls, bool closed, const std::array<double, 2>& past,
                          std::array<TopoDS_Face, 2>& strips) {
    const Ball& first = balls.front();
    const Ball& last = balls.back();
    const double exact = 1.0e-9 * (1.0 + first.center.Distance(last.center) + first.radius);
    const gp_Dir axis = first.ring.Direction();
    const auto alike = [&](const Ball& ball) { return std::abs(ball.turn - first.turn) < 1.0e-9; };
    if (!std::all_of(balls.begin(), balls.end(), alike)) {
        return {};
    }
    const double height = gp_Vec(first.ring.Location(), last.ring.Location()).Dot(axis);
    const double slope = closed || std::abs(height) < exact ? 0.0 : (last.ringRadius - first.ringRadius) / height;
    const auto isAround = [&](const Ball& ball) {
        const gp_Vec offset(first.ring.Location(), ball.ring.Location());
        return offset.Crossed(axis).Magnitude() < exact && ball.ring.Direction().IsEqual(axis, 1.0e-9) &&
               ball.ring.XDirection().IsEqual(first.ring.XDirection(), 1.0e-9) &&
               std::abs(ball.ringRadius - first.ringRadius - slope * offset.Dot(axis)) < exact;
    };
    if (!closed && std::abs(height) > exact && std::all_of(balls.begin(), balls.end(), isAround)) {
        const gp_Ax3 place(first.ring.Location(), axis, first.ring.XDirection());
        const double lean = std::atan(slope);
        const double low = (std::min(0.0, height) - past[height > 0.0 ? 0 : 1]) / std::cos(lean);
        const double high = (std::max(0.0, height) + past[height > 0.0 ? 1 : 0]) / std::cos(lean);
        if (first.ringRadius + std::sin(lean) * std::min(low, high) < kNear) {
            return {};
        }
        for (std::size_t side = 0; side < 2; ++side) {
            const gp_Vec out(first.center, first.feet[2 * side]);
            const gp_Vec along =
                gp_Vec(first.ring.Location(), first.feet[2 * side]).Normalized() * std::sin(lean) + gp_Vec(axis) * std::cos(lean);
            strips[side] =
                BRepBuilderAPI_MakeFace(new Geom_SurfaceOfLinearExtrusion(new Geom_Line(first.feet[2 * side], out), along),
                                        -0.25 * first.radius, 0.25 * first.radius, low, high, kNear);
        }
        if (std::abs(slope) < 1.0e-9) {
            return BRepBuilderAPI_MakeFace(new Geom_CylindricalSurface(place, first.ringRadius), 0.0, first.turn, low, high,
                                           kNear);
        }
        return BRepBuilderAPI_MakeFace(new Geom_ConicalSurface(place, lean, first.ringRadius), 0.0, first.turn, low, high, kNear);
    }
    // A torus: the circles stand around one axis
    const Ball& half = balls[balls.size() / 2];
    if (gp_Vec(first.ring.Location(), half.ring.Location())
            .Crossed(gp_Vec(first.ring.Location(), last.ring.Location()))
            .Magnitude() < exact * exact) {
        return {};
    }
    const gce_MakeCirc through(first.ring.Location(), half.ring.Location(), balls[balls.size() / 4].ring.Location());
    if (!through.IsDone()) {
        return {};
    }
    const gp_Circ path = through.Value();
    const gp_Vec out(path.Location(), first.ring.Location());
    gp_Dir up = path.Axis().Direction();
    if (gp_Vec(up).Crossed(out).Dot(gp_Vec(first.ring.Location(), balls[1].ring.Location())) < 0.0) {
        up.Reverse();
    }
    // Where on the tube the arc starts, and which way it turns
    const gp_Vec tubeStart = first.ring.XDirection();
    const double startAngle = std::atan2(tubeStart.Dot(up), tubeStart.Dot(out.Normalized()));
    const double way =
        gp_Vec(first.ring.YDirection()).Dot(gp_Vec(up) * std::cos(startAngle) - out.Normalized() * std::sin(startAngle)) > 0.0
            ? 1.0
            : -1.0;
    const Handle(Geom_ToroidalSurface) torus =
        new Geom_ToroidalSurface(gp_Ax3(path.Location(), up, out), path.Radius(), first.ringRadius);
    double around = 0.0;
    for (std::size_t i = 0; i < balls.size(); ++i) {
        for (int k = 0; k <= 4; ++k) {
            const double angle = 0.25 * balls[i].turn * k;
            const gp_Pnt at = balls[i].ring.Location().Translated(
                (gp_Vec(balls[i].ring.XDirection()) * std::cos(angle) + gp_Vec(balls[i].ring.YDirection()) * std::sin(angle)) *
                balls[i].ringRadius);
            if (std::abs(balls[i].ringRadius - first.ringRadius) > exact ||
                GeomAPI_ProjectPointOnSurf(at, torus).LowerDistance() > exact) {
                return {};
            }
        }
        if (i > 0) {
            around +=
                gp_Vec(path.Location(), balls[i - 1].ring.Location()).Angle(gp_Vec(path.Location(), balls[i].ring.Location()));
        }
    }
    // An open face starts where its surface does, so that it does not lie over the seam
    const double room = 0.5 * (2.0 * std::numbers::pi - around) - 1.0e-3;
    const double more = closed ? 0.0 : std::min(past[0] / path.Radius(), room);
    const double to = closed ? 2.0 * std::numbers::pi : around + more + std::min(past[1] / path.Radius(), room);
    const gp_Ax1 middle(path.Location(), up);
    torus->Rotate(middle, -more);
    for (std::size_t side = 0; side < 2; ++side) {
        const Handle(Geom_Curve) line = new Geom_Line(first.feet[2 * side], gp_Vec(first.center, first.feet[2 * side]));
        line->Rotate(middle, -more);
        strips[side] = BRepBuilderAPI_MakeFace(new Geom_SurfaceOfRevolution(line, middle), 0.0, to, -0.25 * first.radius,
                                               0.25 * first.radius, kNear);
    }
    return BRepBuilderAPI_MakeFace(torus, 0.0, to, way > 0.0 ? startAngle : startAngle - first.turn,
                                   way > 0.0 ? startAngle + first.turn : startAngle, kNear);
}

} // namespace

Result<Shape> FullRoundFillet(const Shape& solid, const FullRoundSpec& spec, TopologyHistory* history) {
    const TopoDS_Shape& body = UnwrapShape(solid);
    const ShapeMap all = SubShapes(body, TopAbs_FACE);
    std::array<Wall, 3> walls;
    const std::array<const std::vector<int>*, 3> chosen{&spec.firstSide, &spec.middle, &spec.secondSide};
    ShapeMap used;
    for (std::size_t i = 0; i < 3; ++i) {
        for (const int index : *chosen[i]) {
            if (index < 0 || index >= all.Extent() || used.Contains(all.FindKey(index + 1))) {
                return Out::Failure(kNoSides);
            }
            used.Add(all.FindKey(index + 1));
            walls[i].faces.push_back(TopoDS::Face(all.FindKey(index + 1)));
            walls[i].surfaces.push_back(new ShapeAnalysis_Surface(BRep_Tool::Surface(walls[i].faces.back())));
        }
        if (walls[i].faces.empty()) {
            return Out::Failure(kNoSides);
        }
    }
    return Guarded(kNoRound, [&]() -> Out {
        // The edges where the sides meet the middle
        FacesOfEdges facesOf;
        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, facesOf);
        std::array<TopoDS_Wire, 2> rails;
        for (std::size_t side = 0; side < 2; ++side) {
            Handle(NCollection_HSequence<TopoDS_Shape>) edges = new NCollection_HSequence<TopoDS_Shape>;
            for (int i = 1; i <= facesOf.Extent(); ++i) {
                const ShapeList& pair = facesOf.FindFromIndex(i);
                const auto isOf = [&](const Wall& wall, const TopoDS_Shape& face) {
                    return std::any_of(wall.faces.begin(), wall.faces.end(),
                                       [&](const TopoDS_Face& own) { return own.IsSame(face); });
                };
                if (pair.Extent() == 2 && ((isOf(walls[1], pair.First()) && isOf(walls[2 * side], pair.Last())) ||
                                           (isOf(walls[1], pair.Last()) && isOf(walls[2 * side], pair.First())))) {
                    edges->Append(facesOf.FindKey(i));
                }
            }
            const Out rail = ChainOf(edges);
            if (!rail) {
                return Out::Failure("Each side must meet the middle faces along one line of edges");
            }
            rails[side] = TopoDS::Wire(UnwrapShape(rail.value));
        }
        const BRepAdaptor_CompCurve rail(rails[0], true); // By its length, so that it runs evenly from edge to edge
        const double from = rail.FirstParameter();
        const double to = rail.LastParameter();
        const bool closed = rail.Value(from).Distance(rail.Value(to)) < kNear;
        // Past its ends the rail goes on as its curves do, so that the rounding passes through the faces there
        const auto station = [&](double at, gp_Pnt& on, gp_Vec& along) {
            rail.D1(at, on, along);
            along.Normalize();
        };
        // A first ball in the middle of the rail, half as wide as the middle faces there
        gp_Pnt on;
        gp_Vec along;
        station(0.5 * (from + to), on, along);
        const BRepExtrema_DistShapeShape opposite(BRepBuilderAPI_MakeVertex(on).Vertex(), rails[1]);
        gp_Pnt foot;
        gp_Vec outwards;
        gp_Vec outOfMiddle;
        if (!opposite.IsDone() || opposite.NbSolution() < 1 || !walls[0].Touch(on, foot, outwards)) {
            return Out::Failure(kNoRound);
        }
        const gp_Vec width(on, opposite.PointOnShape2(1));
        const double sign = width.Dot(outwards) > 0.0 ? 1.0 : -1.0; // -1 where the rounding takes material away
        if (width.Magnitude() < kNear || !walls[1].Touch(on.Translated(width * 0.5), foot, outOfMiddle) ||
            !walls[2].Touch(opposite.PointOnShape2(1), foot, outwards) || (width.Dot(outwards) < 0.0) != (sign > 0.0)) {
            return Out::Failure(kNoRound);
        }
        // Surfaces that end at their faces go on, for the balls past the ends of the rail. A place on a free
        // surface is found less exactly than on a plane or a cylinder
        double fit = kFit;
        for (Wall& wall : walls) {
            for (Handle(ShapeAnalysis_Surface)& surface : wall.surfaces) {
                fit = surface->Surface()->IsKind(STANDARD_TYPE(Geom_ElementarySurface)) ? fit : 20.0 * kFit;
                Handle(Geom_BoundedSurface) wider = Handle(Geom_BoundedSurface)::DownCast(surface->Surface()->Copy());
                for (int end = 0; end < 4 && !wider.IsNull(); ++end) {
                    if (end < 2 ? !surface->Surface()->IsUPeriodic() : !surface->Surface()->IsVPeriodic()) {
                        GeomLib::ExtendSurfByLength(wider, 2.0 * width.Magnitude(), 2, end < 2, end % 2 == 0);
                    }
                }
                if (!wider.IsNull()) {
                    surface = new ShapeAnalysis_Surface(wider);
                }
            }
        }
        std::map<double, Ball> solved;
        Ball start;
        start.radius = 0.5 * width.Magnitude();
        start.center = on.Translated(width * 0.5 + outOfMiddle * (sign * start.radius));
        const auto ballAt = [&](double at, Ball& ball) {
            if (const auto known = solved.find(at); known != solved.end()) {
                ball = known->second;
                return true;
            }
            // From the nearest ball that is known
            auto next = solved.lower_bound(at);
            if (next == solved.end() || (next != solved.begin() && at - std::prev(next)->first < next->first - at)) {
                next = next == solved.begin() ? next : std::prev(next);
            }
            ball = solved.empty() ? start : next->second;
            gp_Pnt place;
            gp_Vec way;
            station(at, place, way);
            if (!ball.Roll(walls, sign, place, way)) {
                return false;
            }
            solved[at] = ball;
            return true;
        };
        Ball ball;
        constexpr int kSteps = 16;
        std::vector<Ball> balls;
        for (int i = 0; i <= kSteps; ++i) { // From the middle outwards, each from the one before
            const int index = i == 0 ? kSteps / 2 : i <= kSteps / 2 ? kSteps / 2 - i : i;
            if (!ballAt(from + (to - from) * index / kSteps, ball)) {
                return Out::Failure(kNoRound);
            }
        }
        double reach = 0.0;
        for (const auto& known : solved) {
            balls.push_back(known.second);
            reach = std::max(reach, 2.0 * known.second.radius);
        }
        NCollection_Array1<double> joints(1, rail.NbIntervals(GeomAbs_C2) + 1);
        rail.Intervals(joints, GeomAbs_C2);
        // A strip stands on each side where the rounding touches it. The body is cut more reliably along a
        // face that crosses it than along one that only touches it
        std::array<TopoDS_Face, 2> strips;
        TopoDS_Face rounding = ExactRounding(balls, closed, {reach, reach}, strips);
        // No one cylinder, cone or torus along all of the rail: then one for each of its edges, if there is
        ShapeList tools;
        for (int part = joints.Lower(); rounding.IsNull() && joints.Length() > 2 && part < joints.Upper(); ++part) {
            std::vector<Ball> some;
            for (int i = 0; i <= kSteps; ++i) {
                if (!ballAt(joints(part) + (joints(part + 1) - joints(part)) * i / kSteps, ball)) {
                    return Out::Failure(kNoRound);
                }
                some.push_back(ball);
            }
            const double before = closed || part > joints.Lower() ? 0.0 : reach;
            const double after = closed || part + 1 < joints.Upper() ? 0.0 : reach;
            const TopoDS_Face piece = ExactRounding(some, false, {before, after}, strips);
            if (piece.IsNull()) {
                tools.Clear();
                break;
            }
            tools.Append(piece);
            tools.Append(strips[0]);
            tools.Append(strips[1]);
        }
        if (rounding.IsNull() && tools.IsEmpty()) {
            const auto swept = Swept(
                [&](double at, Section& poles) {
                    Ball here;
                    if (!ballAt(at, here)) {
                        return false;
                    }
                    poles = here.Poles();
                    for (const std::size_t side : {std::size_t{0}, std::size_t{2}}) {
                        const gp_XYZ touch = here.feet[side].XYZ();
                        const gp_XYZ out = (touch - here.center.XYZ()) * 0.25;
                        poles.insert(poles.end(), {{touch - out, 1.0}, {touch, 1.0}, {touch + out, 1.0}});
                    }
                    return true;
                },
                closed ? from : from - reach, closed ? to : to + reach, closed,
                {{5, 2, {0.0, 0.5, 1.0}}, {3, 1, {0.0, 0.5, 1.0}}, {3, 1, {0.0, 0.5, 1.0}}}, fit, {joints.begin(), joints.end()});
            if (swept.empty()) {
                return Out::Failure(kNoRound);
            }
            rounding = BRepBuilderAPI_MakeFace(swept[0], kNear);
            strips = {BRepBuilderAPI_MakeFace(swept[1], kNear).Face(), BRepBuilderAPI_MakeFace(swept[2], kNear).Face()};
        }
        // The faces of the body and the rounding divide space into cells. The cells just outside the arcs lie
        // between the rounding and the middle faces: they go away from the body, or come to it
        const TopoDS_Shape copy = CopyOf(body);
        ShapeList parts;
        parts.Append(copy);
        if (tools.IsEmpty()) {
            tools.Append(rounding);
            tools.Append(strips[0]);
            tools.Append(strips[1]);
        }
        parts.Append(tools);
        TopoDS_Shape pieces;
        TopologyHistory cutting;
        const auto join = [&]() {
            BOPAlgo_MakerVolume maker;
            maker.SetArguments(parts);
            maker.SetIntersect(true);
            maker.SetAvoidInternalShapes(true);
            maker.SetRunParallel(false);
            const Handle(Patience) patience = new Patience;
            maker.Perform(patience->Start());
            const ShapeMap cells = SubShapes(maker.HasErrors() ? TopoDS_Shape() : maker.Shape(), TopAbs_SOLID);
            ShapeMap once;
            ShapeMap twice; // Faces between two cells of the new body
            bool isFound = false;
            for (int i = 1; i <= cells.Extent(); ++i) {
                const bool isBetween = std::any_of(balls.begin(), balls.end(), [&](const Ball& here) {
                    for (const double share : {0.25, 0.75}) {
                        const gp_Vec out = gp_Vec(here.ring.XDirection()) * std::cos(share * here.turn) +
                                           gp_Vec(here.ring.YDirection()) * std::sin(share * here.turn);
                        const gp_Pnt probe = here.ring.Location().Translated(out * (here.ringRadius + 1.0e-3 * here.radius));
                        if (BRepClass3d_SolidClassifier(cells.FindKey(i), probe, 1.0e-7).State() == TopAbs_IN) {
                            return true;
                        }
                    }
                    return false;
                });
                isFound = isFound || isBetween;
                if (isBetween ? sign < 0.0 : !LiesIn(body, cells.FindKey(i), 1.0e-3 * reach)) {
                    continue;
                }
                for (TopExp_Explorer face(cells.FindKey(i), TopAbs_FACE); face.More(); face.Next()) {
                    if (once.Contains(face.Current())) {
                        twice.Add(face.Current());
                    }
                    once.Add(face.Current());
                }
            }
            ShapeList faces;
            for (int i = 1; i <= once.Extent(); ++i) {
                if (!twice.Contains(once.FindKey(i))) {
                    faces.Append(once.FindKey(i));
                }
            }
            BOPAlgo_BuilderSolid joiner;
            joiner.SetShapes(faces);
            joiner.Perform();
            if (!isFound || joiner.HasErrors() || joiner.Areas().Extent() != 1) {
                return false;
            }
            pieces = joiner.Areas().First();
            cutting = Followed(copy, pieces, [&](const TopoDS_Shape& shape) { return NowOf(*maker.History(), shape); });
            return true;
        };
        bool isJoined = join();

        if (!isJoined && sign > 0.0) {
            // A groove that is open at its ends: the faces there, made wider, close the space under the rounding
            Bnd_Box around;
            for (const TopoDS_Face& face : walls[1].faces) {
                BRepBndLib::AddOptimal(face, around, false);
            }
            around.Enlarge(reach);
            for (int i = 1; i <= facesOf.Extent(); ++i) {
                const ShapeList& pair = facesOf.FindFromIndex(i);
                for (const TopoDS_Shape& face : pair) {
                    const TopoDS_Shape& other = face.IsSame(pair.First()) ? pair.Last() : pair.First();
                    const auto isMiddle = [&](const TopoDS_Face& middle) { return middle.IsSame(other); };
                    if (used.Contains(face) || std::none_of(walls[1].faces.begin(), walls[1].faces.end(), isMiddle)) {
                        continue;
                    }
                    const Handle(ShapeAnalysis_Surface) wider = new ShapeAnalysis_Surface(BRep_Tool::Surface(TopoDS::Face(face)));
                    Bnd_Box2d place;
                    for (int corner = 0; corner < 8; ++corner) {
                        const gp_Pnt low = around.CornerMin();
                        const gp_Pnt high = around.CornerMax();
                        place.Add(wider->ValueOfUV(gp_Pnt((corner & 1) != 0 ? high.X() : low.X(),
                                                          (corner & 2) != 0 ? high.Y() : low.Y(),
                                                          (corner & 4) != 0 ? high.Z() : low.Z()),
                                                   kNear));
                    }
                    double u0 = 0.0;
                    double v0 = 0.0;
                    double u1 = 0.0;
                    double v1 = 0.0;
                    place.Get(u0, v0, u1, v1);
                    parts.Append(BRepBuilderAPI_MakeFace(wider->Surface(), u0, u1, v0, v1, kNear).Face());
                }
            }
            isJoined = join();
        }
        if (!isJoined) {
            return Out::Failure(kNoRound);
        }
        // The rounding comes in two pieces where it touches the middle faces, and the faces at the ends of a
        // groove get pieces more. They become one face each; faces that were two before stay two
        const ShapeMap facesNow = SubShapes(pieces, TopAbs_FACE);
        std::vector<int> origin(static_cast<std::size_t>(facesNow.Extent()), -1);
        for (std::size_t i = 0; i < cutting.faces.size(); ++i) {
            for (const int image : cutting.faces[i]) {
                origin[static_cast<std::size_t>(image)] = static_cast<int>(i);
            }
        }
        FacesOfEdges besides;
        TopExp::MapShapesAndAncestors(pieces, TopAbs_EDGE, TopAbs_FACE, besides);
        NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> kept;
        for (int i = 1; i <= besides.Extent(); ++i) {
            const ShapeList& pair = besides.FindFromIndex(i);
            const int one = origin[static_cast<std::size_t>(facesNow.FindIndex(pair.First()) - 1)];
            const int two = origin[static_cast<std::size_t>(facesNow.FindIndex(pair.Last()) - 1)];
            const TopoDS_Edge edge = TopoDS::Edge(besides.FindKey(i));
            if (one < 0 || two < 0 || one == two) {
                continue;
            }
            std::array<gp_Vec, 2> normals;
            for (std::size_t side = 0; side < 2; ++side) {
                const TopoDS_Face face = TopoDS::Face(side == 0 ? pair.First() : pair.Last());
                double low = 0.0;
                double high = 0.0;
                const gp_Pnt2d uv = BRep_Tool::CurveOnSurface(edge, face, low, high)->Value(0.5 * (low + high));
                gp_Pnt at;
                gp_Vec alongU;
                gp_Vec alongV;
                BRep_Tool::Surface(face)->D1(uv.X(), uv.Y(), at, alongU, alongV);
                normals[side] = alongU.Crossed(alongV);
            }
            if (normals[0].CrossMagnitude(normals[1]) < 1.0e-6 * normals[0].Magnitude() * normals[1].Magnitude()) {
                kept.Add(edge);
            }
        }
        ShapeUpgrade_UnifySameDomain unify(pieces, true, true, false);
        unify.KeepShapes(kept);
        unify.Build();
        const TopoDS_Shape made = unify.Shape();
        const TopologyHistory merging =
            Followed(pieces, made, [&](const TopoDS_Shape& shape) { return NowOf(*unify.History(), shape); });
        // What goes away or comes lies between the rounding and the middle faces. A face that is much smaller
        // than those and was not there before is a splinter that a failed cut left
        const auto areaOf = [](const TopoDS_Shape& face) {
            GProp_GProps props;
            BRepGProp::SurfaceProperties(face, props);
            return props.Mass();
        };
        double middleArea = 0.0;
        for (const TopoDS_Face& face : walls[1].faces) {
            middleArea += areaOf(face);
        }
        const ShapeMap before = SubShapes(copy, TopAbs_FACE);
        const ShapeMap after = SubShapes(made, TopAbs_FACE);
        for (int i = 1; i <= after.Extent(); ++i) {
            if (!before.Contains(after.FindKey(i)) && areaOf(after.FindKey(i)) < 1.0e-4 * middleArea) {
                return Out::Failure(kNoRound);
            }
        }
        const double moved = sign * (VolumeOf(made) - VolumeOf(body));
        if (!(moved > 0.0) || moved > reach * middleArea || SubShapes(made, TopAbs_SOLID).Extent() != 1) {
            return Out::Failure(kNoRound);
        }
        const TopologyHistory steps = JoinHistories(cutting, merging);
        for (const int index : spec.middle) {
            if (!steps.faces[static_cast<std::size_t>(index)].empty()) {
                return Out::Failure(kNoSides); // A middle face that is still there does not lie between the sides
            }
        }
        if (history != nullptr) {
            *history = steps;
        }
        return Checked(made, kNoRound);
    });
}

} // namespace spark3d::kernel
