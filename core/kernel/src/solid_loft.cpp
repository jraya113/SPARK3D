#include "spark3d/kernel/solid_options.hpp"

#include "solid_helpers.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFill_CompatibleWires.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <NCollection_Array2.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <NCollection_Sequence.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Vertex.hxx>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <utility>

// The sides are computed as rows of points: a smooth curve runs from section to section through each
// point of the outline. Ends and rails then bend these curves, and a surface goes through the result.

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
constexpr int kAcross = 24; // Pieces of one side of the outline
constexpr int kAlong = 12;  // Pieces between two sections

/// A curve through values at growing places, without a bend at its two ends.
template <typename Value>
class Smooth {
public:
    Smooth(std::vector<double> at, std::vector<Value> values) : at_(std::move(at)), values_(std::move(values)) {
        const std::size_t n = at_.size();
        bend_.assign(n, values_.front() * 0.0);
        if (n < 3) {
            return;
        }
        // The usual three-term system for the second derivatives
        std::vector<double> upper(n, 0.0);
        for (std::size_t i = 1; i + 1 < n; ++i) {
            const double before = at_[i] - at_[i - 1];
            const double after = at_[i + 1] - at_[i];
            const double pivot = 2.0 * (before + after) - before * upper[i - 1];
            upper[i] = after / pivot;
            const Value slope = (values_[i + 1] - values_[i]) * (1.0 / after) - (values_[i] - values_[i - 1]) * (1.0 / before);
            bend_[i] = (slope * 6.0 - bend_[i - 1] * before) * (1.0 / pivot);
        }
        for (std::size_t i = n - 1; i-- > 1;) {
            bend_[i] = bend_[i] - bend_[i + 1] * upper[i];
        }
    }
    [[nodiscard]] Value At(double t) const {
        const auto [i, h] = Piece(t);
        const double a = (at_[i + 1] - t) / h;
        const double b = (t - at_[i]) / h;
        return values_[i] * a + values_[i + 1] * b + bend_[i] * ((a * a * a - a) * h * h / 6.0) +
               bend_[i + 1] * ((b * b * b - b) * h * h / 6.0);
    }
    [[nodiscard]] Value Slope(double t) const {
        const auto [i, h] = Piece(t);
        const double a = (at_[i + 1] - t) / h;
        const double b = (t - at_[i]) / h;
        return (values_[i + 1] - values_[i]) * (1.0 / h) - bend_[i] * ((3.0 * a * a - 1.0) * h / 6.0) +
               bend_[i + 1] * ((3.0 * b * b - 1.0) * h / 6.0);
    }

private:
    [[nodiscard]] std::pair<std::size_t, double> Piece(double t) const {
        std::size_t i = 0;
        while (i + 2 < at_.size() && t > at_[i + 1]) {
            ++i;
        }
        return {i, at_[i + 1] - at_[i]};
    }
    std::vector<double> at_;
    std::vector<Value> values_;
    std::vector<Value> bend_;
};

struct Section {
    TopoDS_Shape shape; // A wire or a vertex
    bool isPoint = false;
    std::vector<gp_XYZ> points; // kAcross + 1 for each side. Neighbors repeat their common corner
    gp_XYZ middle;
    gp_Dir normal; // Towards the next section
    std::vector<gp_XYZ> leave; // For each point, the way that goes on from the faces around it
};

/// Points along the outline, and how many sides it has.
int Sample(const TopoDS_Wire& wire, std::vector<gp_XYZ>& points) {
    std::vector<std::pair<TopoDS_Edge, std::pair<double, double>>> sides;
    for (BRepTools_WireExplorer it(wire); it.More(); it.Next()) {
        const BRepAdaptor_Curve curve(it.Current());
        double from = curve.FirstParameter();
        double to = curve.LastParameter();
        if (it.Current().Orientation() == TopAbs_REVERSED) {
            std::swap(from, to);
        }
        sides.push_back({it.Current(), {from, to}});
    }
    if (sides.size() == 1) { // A side that closes on itself would need a seam.
        const double half = 0.5 * (sides[0].second.first + sides[0].second.second);
        sides.push_back({sides[0].first, {half, sides[0].second.second}});
        sides[0].second.second = half;
    }
    for (const auto& [edge, range] : sides) {
        const BRepAdaptor_Curve curve(edge);
        for (int i = 0; i <= kAcross; ++i) {
            points.push_back(curve.Value(range.first + (range.second - range.first) * i / kAcross).XYZ());
        }
    }
    // Corners must be the same point for both sides.
    const std::size_t row = kAcross + 1;
    for (std::size_t s = 0; s < sides.size(); ++s) {
        points[((s + 1) % sides.size()) * row] = points[s * row + kAcross];
    }
    return static_cast<int>(sides.size());
}

/// A line that the sides follow: at the station `t`, the outline at `place` must lie on `at`.
struct Rail {
    Smooth<double> place; // In sides of the outline
    std::function<gp_XYZ(double)> at;
};

/// The first derivatives at the two ends of a curve
using Slopes = std::pair<gp_XYZ, gp_XYZ>;

Handle(Geom_BSplineCurve) Through(const std::vector<gp_Pnt>& points, const std::vector<double>& at, const Slopes* slopes = nullptr) {
    const int n = static_cast<int>(points.size());
    Handle(NCollection_HArray1<gp_Pnt>) all = new NCollection_HArray1<gp_Pnt>(1, n);
    Handle(NCollection_HArray1<double>) places = new NCollection_HArray1<double>(1, n);
    for (int i = 0; i < n; ++i) {
        all->SetValue(i + 1, points[static_cast<std::size_t>(i)]);
        places->SetValue(i + 1, at[static_cast<std::size_t>(i)]);
    }
    GeomAPI_Interpolate curve(all, places, false, 1.0e-12);
    if (slopes != nullptr) {
        curve.Load(gp_Vec(slopes->first), gp_Vec(slopes->second), false);
    }
    curve.Perform();
    return curve.IsDone() ? curve.Curve() : Handle(Geom_BSplineCurve)();
}

/// The surface through rows of points. Two surfaces with the same points at their borders meet there.
/// `starts` and `ends` say how the surface leaves the first row and reaches the last one, unless they are empty.
Handle(Geom_BSplineSurface) SurfaceThrough(const std::vector<std::vector<gp_Pnt>>& rows, const std::vector<double>& across,
                                           const std::vector<double>& along, const std::vector<gp_Pnt>& starts,
                                           const std::vector<gp_Pnt>& ends) {
    std::vector<Handle(Geom_BSplineCurve)> lines;
    Handle(Geom_BSplineCurve) pattern;
    const auto isPoint = [](const std::vector<gp_Pnt>& row) {
        return std::all_of(row.begin(), row.end(), [&](const gp_Pnt& at) { return at.Distance(row.front()) < kNear; });
    };
    for (const auto& row : rows) {
        lines.push_back(isPoint(row) ? Handle(Geom_BSplineCurve)() : Through(row, across));
        if (!lines.back().IsNull()) {
            pattern = lines.back();
        } else if (!isPoint(row)) {
            return {};
        }
    }
    if (pattern.IsNull()) {
        return {};
    }
    for (std::size_t r = 0; r < rows.size(); ++r) { // At a tip, all of the line lies in one point.
        if (lines[r].IsNull()) {
            lines[r] = Handle(Geom_BSplineCurve)::DownCast(pattern->Copy());
            for (int c = 1; c <= lines[r]->NbPoles(); ++c) {
                lines[r]->SetPole(c, rows[r].front());
            }
        }
    }
    const int columns = lines.front()->NbPoles();
    // A spline depends on its points in a linear way, so slopes have poles like the rows do. Equal slopes
    // cannot be interpolated by themselves, but a row that is moved by them can.
    const auto moved = [&](const std::vector<gp_Pnt>& row, const std::vector<gp_Pnt>& slopes) {
        std::vector<gp_Pnt> points;
        for (std::size_t i = 0; i < slopes.size(); ++i) {
            points.emplace_back(row[i].XYZ() + slopes[i].XYZ());
        }
        return points.empty() ? Handle(Geom_BSplineCurve)() : Through(points, across);
    };
    const auto from = moved(rows.front(), starts);
    const auto to = moved(rows.back(), ends);
    if (!starts.empty() && (from.IsNull() || to.IsNull())) {
        return {};
    }
    std::vector<Handle(Geom_BSplineCurve)> crossing;
    for (int c = 1; c <= columns; ++c) {
        std::vector<gp_Pnt> poles;
        for (const auto& line : lines) {
            poles.push_back(line->Pole(c));
        }
        const Slopes slopes = from.IsNull() ? Slopes()
                                            : Slopes(from->Pole(c).XYZ() - poles.front().XYZ(), to->Pole(c).XYZ() - poles.back().XYZ());
        crossing.push_back(Through(poles, along, from.IsNull() ? nullptr : &slopes));
        if (crossing.back().IsNull()) {
            return {};
        }
    }
    const auto& u = lines.front();
    const auto& v = crossing.front();
    NCollection_Array2<gp_Pnt> poles(1, columns, 1, v->NbPoles());
    for (int c = 1; c <= columns; ++c) {
        for (int r = 1; r <= v->NbPoles(); ++r) {
            poles.SetValue(c, r, crossing[static_cast<std::size_t>(c - 1)]->Pole(r));
        }
    }
    return new Geom_BSplineSurface(poles, u->Knots(), v->Knots(), u->Multiplicities(), v->Multiplicities(), u->Degree(),
                                   v->Degree());
}

/// How strongly a rail at `distance` around the outline pulls, when the next one is `reach` away.
double Pull(double distance, double reach) {
    if (distance >= reach) {
        return 0.0;
    }
    const double c = std::cos(0.5 * std::numbers::pi * distance / reach);
    return c * c;
}

class Loft {
public:
    Loft(const std::vector<Shape>& sections, const LoftSpec& spec) : spec_(spec) {
        for (const auto& section : sections) {
            sections_.push_back({UnwrapShape(section), {}, {}, {}, {}, {}});
        }
    }

    Out Build() {
        for (const auto& step : {&Loft::FindSections, &Loft::FindNeighbors, &Loft::FindRails}) {
            if (const std::string problem = (this->*step)(); !problem.empty()) {
                return Out::Failure(problem);
            }
        }
        std::vector<double> along;
        for (std::size_t s = 0; s + 1 < sections_.size(); ++s) {
            for (int i = 0; i < kAlong; ++i) {
                along.push_back(stations_[s] + (stations_[s + 1] - stations_[s]) * i / kAlong);
            }
        }
        along.push_back(stations_.back());

        const std::size_t across = static_cast<std::size_t>(sides_) * (kAcross + 1);
        std::vector<std::vector<gp_XYZ>> rows(along.size(), std::vector<gp_XYZ>(across));
        for (std::size_t c = 0; c < across; ++c) {
            const auto line = LineThrough(c);
            for (std::size_t r = 0; r < along.size(); ++r) {
                rows[r][c] = Bent(line, c, along[r]);
            }
        }
        for (std::size_t r = 0; r < along.size(); ++r) {
            FollowRails(rows[r], along[r]);
        }
        std::vector<gp_XYZ> starts;
        std::vector<gp_XYZ> ends;
        if (rails_.empty() && (!sections_.front().leave.empty() || !sections_.back().leave.empty())) {
            for (std::size_t c = 0; c < across; ++c) {
                const auto line = LineThrough(c);
                starts.push_back(SlopeAtEnd(line, c, true));
                ends.push_back(SlopeAtEnd(line, c, false));
            }
        }
        return Close(rows, along, starts, ends);
    }

private:
    std::string FindSections() {
        if (sections_.size() < 2) {
            return "A loft needs at least two sections";
        }
        NCollection_Sequence<TopoDS_Shape> wires;
        for (std::size_t i = 0; i < sections_.size(); ++i) {
            auto& section = sections_[i];
            section.isPoint = !section.shape.IsNull() && section.shape.ShapeType() == TopAbs_VERTEX;
            if (section.isPoint) {
                if (i != 0 && i + 1 != sections_.size()) {
                    return "Only the first or the last section of a loft can be a point";
                }
                continue;
            }
            const ShapeMap loops = SubShapes(section.shape, TopAbs_WIRE);
            if (loops.Extent() != 1) {
                return "Each section of a loft must be one closed loop without holes";
            }
            wires.Append(CopyOf(loops.FindKey(1)));
        }
        if (wires.IsEmpty()) {
            return "A loft needs at least one section that is not a point";
        }
        if (wires.Length() > 1 && !spec_.matched) { // The same number of sides for all, which begin at matching corners
            BRepFill_CompatibleWires match(wires);
            match.Perform();
            if (!match.IsDone()) {
                return "The sections are too different to join them";
            }
            wires = match.Shape();
        }
        int next = 1;
        for (auto& section : sections_) {
            if (section.isPoint) {
                continue;
            }
            section.shape = wires.Value(next++);
            const int sides = Sample(TopoDS::Wire(section.shape), section.points);
            if (sides_ != 0 && sides != sides_) {
                return "The sections are too different to join them";
            }
            sides_ = sides;
            GProp_GProps mass;
            BRepGProp::LinearProperties(section.shape, mass);
            section.middle = mass.CentreOfMass().XYZ();
        }
        for (auto& section : sections_) {
            if (section.isPoint) {
                section.middle = BRep_Tool::Pnt(TopoDS::Vertex(section.shape)).XYZ();
                section.points.assign(static_cast<std::size_t>(sides_) * (kAcross + 1), section.middle);
            }
        }

        stations_ = {0.0};
        for (std::size_t s = 1; s < sections_.size(); ++s) {
            double sum = 0.0;
            for (std::size_t c = 0; c < sections_[s].points.size(); ++c) {
                sum += (sections_[s].points[c] - sections_[s - 1].points[c]).Modulus();
            }
            const double step = sum / static_cast<double>(sections_[s].points.size());
            if (step < kNear) {
                return "Two sections of the loft lie on each other";
            }
            stations_.push_back(stations_.back() + step);
        }
        for (std::size_t s = 0; s < sections_.size(); ++s) {
            const auto& before = sections_[s == 0 ? 0 : s - 1];
            const auto& after = sections_[std::min(s + 1, sections_.size() - 1)];
            const gp_XYZ way = after.middle - before.middle;
            if (way.Modulus() < kNear) {
                return "Two sections of the loft lie on each other";
            }
            gp_Dir normal(way);
            if (s == 0 && sections_[s].isPoint) {
                normal = ToDirection(spec_.startNormal);
            } else if (s + 1 == sections_.size() && sections_[s].isPoint) {
                normal = ToDirection(spec_.endNormal);
            } else if (const auto plane = PlaneOf(BRepBuilderAPI_MakeFace(TopoDS::Wire(sections_[s].shape), true).Face())) {
                normal = plane->Axis().Direction();
            }
            sections_[s].normal = normal.Dot(gp_Dir(way)) < 0.0 ? normal.Reversed() : normal;
        }
        return {};
    }

    std::string FindNeighbors() {
        if (spec_.startWeight > 0.0 && !spec_.startFace.body.IsNull()) {
            if (const std::string problem = Leave(sections_.front(), spec_.startFace, false); !problem.empty()) {
                return problem;
            }
        }
        return spec_.endWeight > 0.0 && !spec_.endFace.body.IsNull() ? Leave(sections_.back(), spec_.endFace, true) : std::string();
    }

    /// How the faces around `end` go on at each point of the section. `arrives` turns it along the loft.
    std::string Leave(Section& section, const LoftEnd& end, bool arrives) const {
        const TopoDS_Shape& body = UnwrapShape(end.body);
        const ShapeMap faces = SubShapes(body, TopAbs_FACE);
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(end.face + 1));
        gp_Dir outward = PlaneOf(face)->Axis().Direction(); // SectionOfFace has checked that it is flat.
        if (face.Orientation() == TopAbs_REVERSED) {
            outward.Reverse();
        }
        if (outward.Dot(section.normal) * (arrives ? -1.0 : 1.0) < 0.0) {
            return "The loft must lead away from the face where it begins or ends";
        }
        NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> neighbours;
        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, neighbours);

        const std::size_t row = kAcross + 1;
        std::vector<gp_XYZ> normals(section.points.size()); // Of the faces around
        std::vector<gp_XYZ> ways(section.points.size());    // At a right angle to the outline
        const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
        for (std::size_t side = 0; side < static_cast<std::size_t>(sides_); ++side) {
            // The edge that the middle of this side lies on. Its ends would fit two edges.
            const TopoDS_Shape middle = BRepBuilderAPI_MakeVertex(section.points[side * row + kAcross / 2]).Vertex();
            TopoDS_Edge edge;
            double least = 1.0e-3;
            for (int e = 1; e <= edges.Extent(); ++e) {
                const TopoDS_Shape& each = edges.FindKey(e);
                const BRepExtrema_DistShapeShape distance(middle, each);
                if (distance.IsDone() && distance.Value() < least) {
                    least = distance.Value();
                    edge = TopoDS::Edge(each);
                }
            }
            const NCollection_List<TopoDS_Shape>* both = edge.IsNull() ? nullptr : neighbours.Seek(edge);
            if (both == nullptr || both->Extent() != 2) {
                return "The faces around this face could not be found";
            }
            const TopoDS_Face next = TopoDS::Face(both->First().IsSame(face) ? both->Last() : both->First());
            const BRepAdaptor_Curve curve(edge);
            const BRepAdaptor_Surface surface(next);
            for (std::size_t c = side * row; c < (side + 1) * row; ++c) {
                double start = 0.0;
                double stop = 0.0;
                const auto line = BRep_Tool::Curve(edge, start, stop);
                // At an end, the point can lie a little beyond the line.
                const GeomAPI_ProjectPointOnCurve on(section.points[c], line, start, stop);
                const bool atStart = line->Value(start).XYZ().IsEqual(section.points[c], 1.0e-3);
                const double at = on.NbPoints() > 0 ? on.LowerDistanceParameter() : atStart ? start : stop;
                gp_Pnt place;
                gp_Vec tangent;
                curve.D1(at, place, tangent);
                double from = 0.0;
                double to = 0.0;
                const gp_Pnt2d uv = BRep_Tool::CurveOnSurface(edge, next, from, to)->Value(at);
                gp_Vec du;
                gp_Vec dv;
                surface.D1(uv.X(), uv.Y(), place, du, dv);
                const gp_Vec normal = du.Crossed(dv);
                if (normal.Magnitude() < 1.0e-12 || tangent.Magnitude() < 1.0e-12) {
                    return "The faces around this face have no clear direction at its edges";
                }
                normals[c] = normal.Normalized().XYZ();
                gp_XYZ way = normals[c].Crossed(tangent.Normalized().XYZ());
                if (way.Dot(outward.XYZ()) < 0.0) {
                    way.Reverse();
                }
                if (way.Dot(outward.XYZ()) < 0.05) {
                    return "A face beside the end of the loft lies too flat to go on from it";
                }
                ways[c] = way;
            }
        }
        // At a corner, the sides can only follow the line where both faces meet.
        const auto corner = [&](std::size_t c, std::size_t other) {
            gp_XYZ way = normals[c].Crossed(normals[other]);
            if (way.Modulus() < 1.0e-3) {
                return ways[c];
            }
            way.Normalize();
            return way.Dot(outward.XYZ()) < 0.0 ? way.Reversed() : way;
        };
        section.leave.resize(section.points.size());
        for (std::size_t side = 0; side < static_cast<std::size_t>(sides_); ++side) {
            const std::size_t first = side * row;
            const std::size_t last = first + kAcross;
            const auto count = static_cast<std::size_t>(sides_);
            const gp_XYZ before = corner(first, ((side + count - 1) % count) * row + kAcross) - ways[first];
            const gp_XYZ after = corner(last, ((side + 1) % count) * row) - ways[last];
            for (std::size_t c = first; c <= last; ++c) {
                const double part = static_cast<double>(c - first) / kAcross;
                gp_XYZ way = ways[c] + before * (1.0 - part) + after * part;
                way -= normals[c] * way.Dot(normals[c]);
                section.leave[c] = arrives ? way.Reversed() : way;
            }
        }
        return {};
    }

    /// Where on the outline of a section the point lies, in sides.
    [[nodiscard]] double PlaceOf(const Section& section, const gp_Pnt& at) const {
        const std::size_t row = kAcross + 1;
        double best = std::numeric_limits<double>::max();
        double place = 0.0;
        for (std::size_t c = 0; c + 1 < section.points.size(); ++c) {
            if (c % row == kAcross) {
                continue; // The step to the next side has no length.
            }
            const gp_XYZ step = section.points[c + 1] - section.points[c];
            const double size = step.SquareModulus();
            const double part = size < 1.0e-24 ? 0.0 : std::clamp((at.XYZ() - section.points[c]).Dot(step) / size, 0.0, 1.0);
            const double distance = (section.points[c] + step * part - at.XYZ()).Modulus();
            if (distance < best) {
                best = distance;
                place = static_cast<double>(c / row) + (static_cast<double>(c % row) + part) / kAcross;
            }
        }
        return place;
    }

    std::string FindRails() {
        for (const auto& given : spec_.rails) {
            const TopoDS_Wire wire = TopoDS::Wire(UnwrapShape(given));
            const auto curve = std::make_shared<BRepAdaptor_CompCurve>(wire);
            std::vector<double> parameters;
            std::vector<double> places(sections_.size(), -1.0);
            for (std::size_t s = 0; s < sections_.size(); ++s) {
                const BRepExtrema_DistShapeShape touch(sections_[s].shape, wire);
                // Hand-drawn rails end on the outline only roughly.
                if (!touch.IsDone() || touch.NbSolution() < 1 || touch.Value() > 0.01) {
                    return "Every guide rail must touch the outline of every section";
                }
                const gp_Pnt at = touch.PointOnShape2(1);
                parameters.push_back(ParameterAt(*curve, at));
                if (!sections_[s].isPoint) {
                    places[s] = PlaceOf(sections_[s], at);
                }
            }
            const bool forward = parameters.back() > parameters.front();
            for (std::size_t s = 1; s < parameters.size(); ++s) {
                if ((parameters[s] > parameters[s - 1]) != forward || std::abs(parameters[s] - parameters[s - 1]) < 1.0e-9) {
                    return "A guide rail must pass the sections in their order";
                }
            }
            if (sections_.front().isPoint) {
                places.front() = places[1];
            }
            if (sections_.back().isPoint) {
                places.back() = places[places.size() - 2];
            }
            for (std::size_t s = 1; s < places.size(); ++s) { // The shorter way around the outline
                places[s] -= sides_ * std::round((places[s] - places[s - 1]) / sides_);
            }
            rails_.push_back({Smooth<double>(stations_, places), [this, curve, parameters](double t) {
                                  return OnRail(*curve, parameters, t);
                              }});
        }
        for (std::size_t a = 0; a < rails_.size(); ++a) {
            for (std::size_t b = a + 1; b < rails_.size(); ++b) {
                for (std::size_t s = 0; s < sections_.size(); ++s) {
                    if (!sections_[s].isPoint && Around(rails_[a].place.At(stations_[s]), rails_[b].place.At(stations_[s])) < 0.02) {
                        return "Two guide rails touch a section at the same place";
                    }
                }
            }
        }
        return {};
    }

    static double ParameterAt(const BRepAdaptor_CompCurve& curve, const gp_Pnt& at) {
        const double first = curve.FirstParameter();
        const double step = (curve.LastParameter() - first) / 2000.0;
        double best = first;
        double least = std::numeric_limits<double>::max();
        for (int i = 0; i <= 2000; ++i) {
            if (const double d = curve.Value(first + step * i).SquareDistance(at); d < least) {
                least = d;
                best = first + step * i;
            }
        }
        double low = std::max(first, best - step);
        double high = std::min(curve.LastParameter(), best + step);
        for (int i = 0; i < 60; ++i) {
            const double a = low + (high - low) / 3.0;
            const double b = high - (high - low) / 3.0;
            if (curve.Value(a).SquareDistance(at) < curve.Value(b).SquareDistance(at)) {
                high = b;
            } else {
                low = a;
            }
        }
        return 0.5 * (low + high);
    }

    /// Where the rail passes the level of the station `t`.
    [[nodiscard]] gp_XYZ OnRail(const BRepAdaptor_CompCurve& curve, const std::vector<double>& parameters, double t) const {
        std::size_t s = 0;
        while (s + 2 < stations_.size() && t > stations_[s + 1]) {
            ++s;
        }
        const double part = (t - stations_[s]) / (stations_[s + 1] - stations_[s]);
        double low = parameters[s];
        double high = parameters[s + 1];
        if (part <= 0.0 || part >= 1.0) {
            return curve.Value(part <= 0.0 ? low : high).XYZ();
        }
        const double plain = low + (high - low) * part;
        const gp_XYZ middle = Middles().At(t);
        const gp_XYZ normal = Normals().At(t);
        const auto level = [&](double at) { return (curve.Value(at).XYZ() - middle).Dot(normal); };
        if (level(low) >= 0.0 || level(high) <= 0.0) {
            return curve.Value(plain).XYZ();
        }
        for (int i = 0; i < 60; ++i) {
            const double half = 0.5 * (low + high);
            (level(half) < 0.0 ? low : high) = half;
        }
        return curve.Value(0.5 * (low + high)).XYZ();
    }
    [[nodiscard]] Smooth<gp_XYZ> Middles() const {
        std::vector<gp_XYZ> all;
        for (const auto& section : sections_) {
            all.push_back(section.middle);
        }
        return {stations_, all};
    }
    [[nodiscard]] Smooth<gp_XYZ> Normals() const {
        std::vector<gp_XYZ> all;
        for (const auto& section : sections_) {
            all.push_back(section.normal.XYZ());
        }
        return {stations_, all};
    }

    [[nodiscard]] Smooth<gp_XYZ> LineThrough(std::size_t column) const {
        std::vector<gp_XYZ> all;
        for (const auto& section : sections_) {
            all.push_back(section.points[column]);
        }
        return {stations_, all};
    }

    /// The way that the sides must take at an end. `line` starts or ends there with `slope`.
    static gp_XYZ WantedSlope(const Section& end, const gp_XYZ& slope, double weight, std::size_t column) {
        if (!end.leave.empty()) {
            return end.leave[column] * weight;
        }
        const gp_XYZ normal = end.normal.XYZ();
        return end.isPoint ? (slope - normal * slope.Dot(normal)) * weight : normal * weight;
    }

    [[nodiscard]] gp_XYZ SlopeAtEnd(const Smooth<gp_XYZ>& line, std::size_t column, bool atStart) const {
        const gp_XYZ slope = line.Slope(atStart ? stations_.front() : stations_.back());
        const double weight = atStart ? spec_.startWeight : spec_.endWeight;
        return weight > 0.0 ? WantedSlope(atStart ? sections_.front() : sections_.back(), slope, weight, column) : slope;
    }

    [[nodiscard]] gp_XYZ Bent(const Smooth<gp_XYZ>& line, std::size_t column, double t) const {
        gp_XYZ at = line.At(t);
        const std::size_t last = stations_.size() - 1;
        if (spec_.startWeight > 0.0 && t < stations_[1]) {
            const double size = stations_[1] - stations_[0];
            const double part = (t - stations_[0]) / size;
            const gp_XYZ slope = line.Slope(stations_[0]);
            at += (WantedSlope(sections_[0], slope, spec_.startWeight, column) - slope) * (size * part * (1.0 - part) * (1.0 - part));
        }
        if (spec_.endWeight > 0.0 && t > stations_[last - 1]) {
            const double size = stations_[last] - stations_[last - 1];
            const double part = (stations_[last] - t) / size;
            const gp_XYZ slope = line.Slope(stations_[last]);
            at -= (WantedSlope(sections_[last], slope, spec_.endWeight, column) - slope) * (size * part * (1.0 - part) * (1.0 - part));
        }
        return at;
    }

    [[nodiscard]] double Around(double a, double b) const {
        return std::abs(std::remainder(a - b, static_cast<double>(sides_)));
    }

    /// Moves the points of one row so that it touches every rail.
    void FollowRails(std::vector<gp_XYZ>& row, double t) const {
        if (rails_.empty()) {
            return;
        }
        const std::vector<gp_XYZ> before = row;
        const auto on = [&](double place) {
            const double wrapped = place - sides_ * std::floor(place / sides_);
            const auto side = std::min(static_cast<int>(wrapped), sides_ - 1);
            const double part = (wrapped - side) * kAcross;
            const int step = std::min(static_cast<int>(part), kAcross - 1);
            const auto c = static_cast<std::size_t>(side * (kAcross + 1) + step);
            return before[c] + (before[c + 1] - before[c]) * (part - step);
        };
        std::vector<double> places;
        std::vector<gp_XYZ> moves;
        for (const auto& rail : rails_) {
            places.push_back(rail.place.At(t));
            moves.push_back(rail.at(t) - on(places.back()));
        }
        for (std::size_t c = 0; c < row.size(); ++c) {
            const double place = static_cast<double>(c / (kAcross + 1)) + static_cast<double>(c % (kAcross + 1)) / kAcross;
            for (std::size_t r = 0; r < rails_.size(); ++r) {
                // From this rail to the next one on that side of it. Alone, it reaches half around.
                double reach = 0.5 * sides_;
                double distance = Around(place, places[r]);
                if (rails_.size() > 1) {
                    double up = sides_;
                    double down = sides_;
                    for (std::size_t o = 0; o < rails_.size(); ++o) {
                        if (o != r) {
                            const double gap = places[o] - places[r];
                            const double wrapped = gap - sides_ * std::floor(gap / sides_);
                            up = std::min(up, wrapped);
                            down = std::min(down, sides_ - wrapped);
                        }
                    }
                    const double forward = place - places[r] - sides_ * std::floor((place - places[r]) / sides_);
                    if (forward <= up) {
                        distance = forward;
                        reach = up;
                    } else if (sides_ - forward <= down) {
                        distance = sides_ - forward;
                        reach = down;
                    } else {
                        continue;
                    }
                }
                row[c] += moves[r] * Pull(distance, reach);
            }
        }
    }

    [[nodiscard]] Out Close(const std::vector<std::vector<gp_XYZ>>& rows, const std::vector<double>& along,
                            const std::vector<gp_XYZ>& starts, const std::vector<gp_XYZ>& ends) const {
        const char* failed = "The sections could not be joined. They may cross each other";
        std::vector<double> across;
        for (int i = 0; i <= kAcross; ++i) {
            across.push_back(static_cast<double>(i) / kAcross);
        }
        BRepBuilderAPI_Sewing sewing(1.0e-4);
        Handle(NCollection_HSequence<TopoDS_Shape>) first = new NCollection_HSequence<TopoDS_Shape>();
        Handle(NCollection_HSequence<TopoDS_Shape>) last = new NCollection_HSequence<TopoDS_Shape>();
        for (int side = 0; side < sides_; ++side) {
            std::vector<std::vector<gp_Pnt>> patch;
            for (const auto& row : rows) {
                auto& points = patch.emplace_back();
                for (int i = 0; i <= kAcross; ++i) {
                    points.emplace_back(row[static_cast<std::size_t>(side * (kAcross + 1) + i)]);
                }
            }
            const auto partOf = [&](const std::vector<gp_XYZ>& slopes) {
                std::vector<gp_Pnt> part;
                for (std::size_t i = 0; !slopes.empty() && i <= kAcross; ++i) {
                    part.emplace_back(slopes[static_cast<std::size_t>(side) * (kAcross + 1) + i]);
                }
                return part;
            };
            const auto surface = SurfaceThrough(patch, across, along, partOf(starts), partOf(ends));
            const BRepBuilderAPI_MakeFace face = surface.IsNull() ? BRepBuilderAPI_MakeFace() : BRepBuilderAPI_MakeFace(surface, 1.0e-6);
            if (surface.IsNull() || !face.IsDone()) {
                return Out::Failure(failed);
            }
            sewing.Add(face.Face());
            if (!sections_.front().isPoint) {
                first->Append(BRepBuilderAPI_MakeEdge(surface->VIso(along.front())).Edge());
            }
            if (!sections_.back().isPoint) {
                last->Append(BRepBuilderAPI_MakeEdge(surface->VIso(along.back())).Edge());
            }
        }
        for (const auto& end : {first, last}) {
            if (end->IsEmpty()) {
                continue;
            }
            const auto loop = ChainOf(end);
            const BRepBuilderAPI_MakeFace lid = loop ? BRepBuilderAPI_MakeFace(TopoDS::Wire(UnwrapShape(loop.value)), true)
                                                     : BRepBuilderAPI_MakeFace();
            if (!loop || !lid.IsDone()) {
                return Out::Failure(failed);
            }
            sewing.Add(lid.Face());
        }
        sewing.Perform();
        const ShapeMap shells = SubShapes(sewing.SewedShape(), TopAbs_SHELL);
        if (shells.Extent() != 1 || sewing.NbFreeEdges() != 0) {
            return Out::Failure(failed);
        }
        TopoDS_Shape solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(shells.FindKey(1))).Solid();
        OrientSolid(solid);
        return Checked(solid, failed);
    }

    LoftSpec spec_;
    std::vector<Section> sections_;
    std::vector<double> stations_; // One for each section
    std::vector<Rail> rails_;
    int sides_ = 0;
};

} // namespace

Result<Shape> SectionOfFace(const LoftEnd& end) {
    return Guarded("This face cannot be the end of a loft", [&]() -> Out {
        const ShapeMap faces = SubShapes(UnwrapShape(end.body), TopAbs_FACE);
        if (end.face < 0 || end.face >= faces.Extent()) {
            return Out::Failure("The face at the end of the loft was not found");
        }
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(end.face + 1));
        if (!PlaneOf(face)) {
            return Out::Failure("A loft can only begin or end at a flat face");
        }
        if (SubShapes(face, TopAbs_WIRE).Extent() != 1) {
            return Out::Failure("A loft cannot begin or end at a face with holes");
        }
        return Out::Success(WrapShape(face));
    });
}

Result<Shape> LoftSectionsWith(const std::vector<Shape>& sections, const LoftSpec& spec) {
    return Guarded("The sections could not be joined", [&]() -> Out { return Loft(sections, spec).Build(); });
}

} // namespace spark3d::kernel
