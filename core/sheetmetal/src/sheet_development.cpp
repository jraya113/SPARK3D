#include "sheet_development.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <numbers>
#include <set>
#include <utility>

namespace spark3d::sheetmetal {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

double SheetRegion::TurnOf(const gp_Pnt& point) const {
    const gp_Vec along(axis.Direction());
    const auto arm = [&](const gp_Pnt& p) {
        const gp_Vec v(axis.Location(), p);
        return v - along * v.Dot(along);
    };
    const double turn = arm(start).AngleWithRef(arm(point), along);
    // A bend never begins behind its first line, so anything far below zero went around.
    return turn < -std::numbers::pi / 720.0 ? turn + 2.0 * std::numbers::pi : turn;
}

gp_Pnt SheetRegion::Flatten(const gp_Pnt& point) const {
    if (!isBend) {
        return point.Transformed(toFlat);
    }
    const double turn = TurnOf(point);
    const gp_Pnt rolled = point.Rotated(axis, -turn).Transformed(toFlat);
    const double way = turn * neutralRadius;
    return {rolled.X() + out.X() * way, rolled.Y() + out.Y() * way, rolled.Z()};
}

gp_Trsf SheetRegion::AfterBend() const {
    gp_Trsf unroll;
    unroll.SetRotation(axis, -angle);
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(out.X(), out.Y(), 0.0) * (angle * neutralRadius));
    return shift * toFlat * unroll;
}

namespace {

using EdgeFaces = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

Vec2 Flat(const gp_Pnt& p) {
    return {p.X(), p.Y()};
}

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

constexpr char kNotASheet[] =
    "Part of the body is not a sheet of the same thickness that is joined by bends, so it cannot be unfolded";

class Developer {
public:
    Developer(const TopoDS_Solid& solid, const UnfoldOptions& options) : options_(options) {
        result_.solid = solid;
        result_.kFactor = options.kFactor;
        faces_ = SubShapes(solid, TopAbs_FACE);
        TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, edgeFaces_);
        regionOf_.assign(static_cast<std::size_t>(faces_.Extent()) + 1, -1);
    }

    kernel::Result<DevelopmentPtr> Run() {
        using Out = kernel::Result<DevelopmentPtr>;
        for (const auto step : {&Developer::PlaceFirst, &Developer::Spread, &Developer::FindOutline,
                                &Developer::CheckRest, &Developer::PlaceMarks, &Developer::PlacePunches}) {
            const std::string problem = (this->*step)();
            if (!problem.empty()) {
                return Out::Failure(problem);
            }
        }
        return Out::Success(std::make_shared<const SheetDevelopment>(std::move(result_)));
    }

private:
    const UnfoldOptions& options_;
    SheetDevelopment result_;
    ShapeMap faces_;
    EdgeFaces edgeFaces_;
    std::vector<int> regionOf_;  // By 1-based face, -1 for none
    std::set<int> formFaces_;    // Faces of punched shapes

    [[nodiscard]] const TopoDS_Face& Face(int i) const { return TopoDS::Face(faces_(i)); }
    [[nodiscard]] int RegionOf(int face) const { return regionOf_[static_cast<std::size_t>(face)]; }

    std::string PlaceFirst() {
        int first = options_.stationaryFace + 1;
        double best = 0.0;
        if (options_.stationaryFace < 0) {
            double bestUp = 0.0;
            for (int i = 1; i <= faces_.Extent(); ++i) {
                const BRepAdaptor_Surface surface(Face(i), false);
                if (surface.GetType() != GeomAbs_Plane) {
                    continue;
                }
                const double area = AreaOf(faces_(i));
                const auto inside = PointInside(Face(i));
                const double up = inside ? inside->normal.Z() : 0.0;
                // The two sides of a sheet differ a little, for example by a countersink.
                const bool same = std::abs(area - best) <= 0.05 * best;
                if ((area > best && !same) || (same && up > bestUp + 1.0e-6)) {
                    best = std::max(best, area);
                    bestUp = up;
                    first = i;
                }
            }
        }
        if (options_.stationaryFace < 0) {
            // A rolled sheet has no large flat face, only its narrow ends are flat.
            for (int i = 1; i <= faces_.Extent(); ++i) {
                if (BRepAdaptor_Surface(Face(i), false).GetType() == GeomAbs_Cylinder && AreaOf(faces_(i)) > best &&
                    DepthAt(i) < DepthAt(first)) {
                    return PlaceRolled(i);
                }
            }
        } else if (first >= 1 && first <= faces_.Extent() &&
                   BRepAdaptor_Surface(Face(first), false).GetType() == GeomAbs_Cylinder) {
            return PlaceRolled(first);
        }
        if (first < 1 || first > faces_.Extent() ||
            BRepAdaptor_Surface(Face(first), false).GetType() != GeomAbs_Plane) {
            return "Pick a flat face of the sheet to keep in place";
        }
        const auto inside = PointInside(Face(first));
        if (!inside) {
            return "The flat face of the sheet could not be read";
        }
        result_.thickness = MaterialDepth(result_.solid, inside->point, inside->normal.Reversed());
        if (result_.thickness <= kLengthTolerance) {
            return "The thickness of the sheet could not be measured";
        }

        // Keep the X axis of the part, so that a sheet that lies flat is not turned.
        gp_Vec x(1.0, 0.0, 0.0);
        const gp_Vec n(inside->normal);
        x -= n * x.Dot(n);
        if (x.Magnitude() < 1.0e-3) {
            x = gp_Vec(0.0, 1.0, 0.0);
            x -= n * x.Dot(n);
        }
        SheetRegion region;
        region.toFlat.SetTransformation(gp_Ax3(inside->point, inside->normal, gp_Dir(x)));
        AddRegion(first, std::move(region));
        return {};
    }

    /// How thick the body is behind a face. Very large for a face that does not exist.
    [[nodiscard]] double DepthAt(int face) const {
        const auto inside = face >= 1 ? PointInside(Face(face)) : std::nullopt;
        return inside ? MaterialDepth(result_.solid, inside->point, inside->normal.Reversed())
                      : std::numeric_limits<double>::max();
    }

    /// Begins with a round face, at the free end of the row of bends that it belongs to.
    std::string PlaceRolled(int face) {
        result_.thickness = DepthAt(face);
        std::set<int> seen;
        while (seen.insert(face).second) {
            int onward = 0;
            for (TopExp_Explorer edges(Face(face), TopAbs_EDGE); edges.More(); edges.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(edges.Current());
                if (BRep_Tool::Degenerated(edge)) {
                    continue;
                }
                const BRepAdaptor_Curve curve(edge);
                if (curve.GetType() != GeomAbs_Line) {
                    continue;
                }
                const int next = Across(edge, face);
                if (next == 0) {
                    return "The sheet closes on itself. Cut a rip into it first";
                }
                const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
                if (RunsOn(face, next, middle)) {
                    onward = seen.contains(next) ? onward : next;
                    continue;
                }
                const auto normal = NormalAt(Face(face), middle);
                if (!normal || !normal->IsNormal(curve.Line().Direction(), kAngleTolerance)) {
                    continue;
                }
                gp_Trsf entry;
                entry.SetTransformation(gp_Ax3(middle, *normal, curve.Line().Direction()));
                if (auto bend = MakeBend(face, edge, curve, middle, entry)) {
                    AddRegion(face, std::move(*bend));
                    return {};
                }
            }
            if (onward == 0) {
                break;
            }
            face = onward;
        }
        return kNotASheet;
    }

    void AddRegion(int face, SheetRegion region) {
        region.face = Face(face);
        region.faceIndex = face - 1;
        regionOf_[static_cast<std::size_t>(face)] = static_cast<int>(result_.regions.size());
        result_.regions.push_back(std::move(region));
    }

    /// The face on the other side of an edge, or 0.
    [[nodiscard]] int Across(const TopoDS_Shape& edge, int face) const {
        for (const auto& other : edgeFaces_.FindFromKey(edge)) {
            const int index = faces_.FindIndex(other);
            if (index != face) {
                return index;
            }
        }
        return 0;
    }

    [[nodiscard]] bool RunsOn(int from, int to, const gp_Pnt& middle) const {
        const auto a = NormalAt(Face(from), middle);
        const auto b = NormalAt(Face(to), middle);
        return a && b && a->Angle(*b) < kAngleTolerance;
    }

    std::string Spread() {
        for (std::size_t current = 0; current < result_.regions.size(); ++current) {
            const int face = result_.regions[current].faceIndex + 1;
            const gp_Trsf after = result_.regions[current].isBend ? result_.regions[current].AfterBend()
                                                                  : result_.regions[current].toFlat;
            for (TopExp_Explorer edges(result_.regions[current].face, TopAbs_EDGE); edges.More(); edges.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(edges.Current());
                if (BRep_Tool::Degenerated(edge)) {
                    continue;
                }
                const BRepAdaptor_Curve curve(edge);
                if (curve.GetType() != GeomAbs_Line) {
                    continue;
                }
                const gp_Pnt middle = curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter()));
                const int next = Across(edge, face);
                if (next == 0) {
                    if (BRep_Tool::IsClosed(edge, Face(face))) {
                        return "The sheet closes on itself. Cut a rip into it first";
                    }
                    continue;
                }
                if (!RunsOn(face, next, middle)) {
                    continue;
                }
                const SheetRegion& here = result_.regions[current];
                if (RegionOf(next) >= 0) {
                    const auto& there = result_.regions[static_cast<std::size_t>(RegionOf(next))];
                    if (here.Flatten(middle).Distance(there.Flatten(middle)) > 10.0 * kLengthTolerance) {
                        return "The sheet closes on itself. Cut a rip into it first";
                    }
                    continue;
                }
                // Behind a bend only what lies at its far end is still in the right place.
                if (here.isBend && std::abs(here.TurnOf(middle) - here.angle) > kAngleTolerance) {
                    continue;
                }
                const BRepAdaptor_Surface surface(Face(next), false);
                if (surface.GetType() == GeomAbs_Plane) {
                    SheetRegion plate;
                    plate.toFlat = after;
                    plate.parent = static_cast<int>(current);
                    AddRegion(next, std::move(plate));
                } else if (surface.GetType() == GeomAbs_Cylinder) {
                    auto bend = MakeBend(next, edge, curve, middle, after);
                    if (bend) {
                        bend->parent = static_cast<int>(current);
                        AddRegion(next, std::move(*bend));
                    }
                } else {
                    return "The sheet has a curved part that is not a plain bend, so it cannot be "
                           "unfolded";
                }
            }
        }
        return {};
    }

    /// Nothing when the round face is not a bend of the sheet, such as a rounded edge.
    std::optional<SheetRegion> MakeBend(int face, const TopoDS_Edge& edge, const BRepAdaptor_Curve& line,
                                        const gp_Pnt& middle, const gp_Trsf& entry) const {
        const gp_Cylinder cylinder = BRepAdaptor_Surface(Face(face), false).Cylinder();
        if (!cylinder.Axis().Direction().IsParallel(line.Line().Direction(), kAngleTolerance)) {
            return std::nullopt;
        }
        const auto inside = PointInside(Face(face));
        const auto normal = NormalAt(Face(face), middle);
        if (!inside || !normal) {
            return std::nullopt;
        }
        const double depth = MaterialDepth(result_.solid, inside->point, inside->normal.Reversed());
        if (std::abs(depth - result_.thickness) > 0.02 * result_.thickness + kLengthTolerance) {
            return std::nullopt;
        }

        const gp_Vec along(cylinder.Axis().Direction());
        const gp_Vec fromAxis(cylinder.Axis().Location(), middle);
        const gp_Vec arm = fromAxis - along * fromAxis.Dot(along);

        SheetRegion bend;
        bend.isBend = true;
        bend.toFlat = entry;
        bend.start = middle;
        // The face lies on the left of its edges when seen from outside.
        gp_Vec tangent(line.Line().Direction());
        if (OrientationIn(Face(face), edge) == TopAbs_REVERSED) {
            tangent.Reverse();
        }
        const gp_Vec into = gp_Vec(*normal).Crossed(tangent);
        bend.axis = gp_Ax1(cylinder.Axis().Location(), gp_Dir(arm.Crossed(into)));
        const gp_Vec flatInto = into.Transformed(entry);
        bend.out = gp_Vec2d(flatInto.X(), flatInto.Y()).Normalized();
        bend.up = arm.Dot(gp_Vec(*normal)) < 0.0;
        bend.innerRadius = bend.up ? cylinder.Radius() : cylinder.Radius() - result_.thickness;
        bend.neutralRadius = bend.innerRadius + result_.kFactor * result_.thickness;
        for (TopExp_Explorer edges(Face(face), TopAbs_EDGE); edges.More(); edges.Next()) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(edges.Current()));
            constexpr int kSteps = 8;
            for (int i = 0; i <= kSteps; ++i) {
                const double t = curve.FirstParameter() +
                                 (curve.LastParameter() - curve.FirstParameter()) * i / kSteps;
                bend.angle = std::max(bend.angle, bend.TurnOf(curve.Value(t)));
            }
        }
        return bend;
    }

    static TopAbs_Orientation OrientationIn(const TopoDS_Face& face, const TopoDS_Shape& edge) {
        for (TopExp_Explorer edges(face, TopAbs_EDGE); edges.More(); edges.Next()) {
            if (edges.Current().IsSame(edge)) {
                return edges.Current().Orientation();
            }
        }
        return TopAbs_EXTERNAL;
    }

    // --- Lines for forming ---

    /// Whether a point lies on this flat piece: 1 on the side that faces the viewer, -1 on the far side.
    [[nodiscard]] int SideOf(const SheetRegion& region, const gp_Pnt& point) const {
        if (region.isBend) {
            return 0;
        }
        const double tolerance = 0.02 * result_.thickness + kLengthTolerance;
        gp_Pnt flat = point.Transformed(region.toFlat);
        const int side = std::abs(flat.Z()) < tolerance ? 1 : std::abs(flat.Z() + result_.thickness) < tolerance ? -1 : 0;
        if (side == 0) {
            return 0;
        }
        flat.SetZ(0.0);
        const BRepClass_FaceClassifier place(region.face, flat.Transformed(region.toFlat.Inverted()), kLengthTolerance);
        return place.State() == TopAbs_IN || place.State() == TopAbs_ON ? side : 0;
    }

    std::string PlaceMarks() {
        result_.marks = options_.marks;
        for (std::size_t m = 0; m < result_.marks.size(); ++m) {
            bool isFarSide = false;
            for (const auto& [a, b] : result_.marks[m].lines) {
                const gp_Pnt from(a.x, a.y, a.z);
                const gp_Pnt to(b.x, b.y, b.z);
                bool isPlaced = false;
                for (const double part : {0.5, 0.25, 0.75, 0.02, 0.98}) { // The middle can lie in a hole.
                    const gp_Pnt point = from.Translated(gp_Vec(from, to) * part);
                    for (std::size_t r = 0; r < result_.regions.size() && !isPlaced; ++r) {
                        const auto& region = result_.regions[r];
                        const int side = SideOf(region, point);
                        if (side == 0) {
                            continue;
                        }
                        const auto onTop = [&](const gp_Pnt& p) {
                            gp_Pnt flat = p.Transformed(region.toFlat);
                            flat.SetZ(0.0);
                            return flat.Transformed(region.toFlat.Inverted());
                        };
                        result_.placedMarks.push_back({static_cast<int>(m), static_cast<int>(r), onTop(from), onTop(to)});
                        isFarSide = side < 0;
                        isPlaced = true;
                    }
                }
                result_.lostMarks += isPlaced ? 0 : 1;
            }
            if (isFarSide) {
                result_.marks[m].up = !result_.marks[m].up;
            }
        }
        return {};
    }

    /// The middle of a punch is usually a hole, so the sheet around it says on which piece it lies.
    std::string PlacePunches() {
        constexpr int kAround = 12;
        result_.punches = options_.punches;
        for (std::size_t p = 0; p < result_.punches.size(); ++p) {
            auto& punch = result_.punches[p];
            const gp_Ax2 face(gp_Pnt(0.0, 0.0, 0.0), gp_Dir(punch.normal.x, punch.normal.y, punch.normal.z));
            bool isFarSide = false;
            for (const auto& place : punch.places) {
                const gp_Pnt at(place.x, place.y, place.z);
                std::optional<int> found;
                for (int i = 0; i < kAround && !found; ++i) {
                    const double angle = 2.0 * std::numbers::pi * i / kAround;
                    const gp_Vec way = gp_Vec(face.XDirection()) * std::cos(angle) + gp_Vec(face.YDirection()) * std::sin(angle);
                    const gp_Pnt beside = at.Translated(way * (punch.reachMm + 10.0 * kLengthTolerance));
                    for (std::size_t r = 0; r < result_.regions.size() && !found; ++r) {
                        if (const int side = SideOf(result_.regions[r], beside); side != 0) {
                            found = static_cast<int>(r);
                            isFarSide = side < 0;
                        }
                    }
                }
                if (found) {
                    result_.placedPunches.push_back({static_cast<int>(p), *found, at});
                }
            }
            if (isFarSide) {
                punch.up = !punch.up;
            }
        }
        return {};
    }

    // --- Outline ---

    /// Whether the sheet goes on behind this edge of a region.
    [[nodiscard]] bool IsShared(const TopoDS_Shape& edge, int face) const {
        const int next = Across(edge, face);
        if (next == 0 || RegionOf(next) < 0) {
            return false;
        }
        const BRepAdaptor_Curve curve(TopoDS::Edge(edge));
        return RunsOn(face, next, curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())));
    }

    /// Whether a face lies on the far side of the sheet.
    [[nodiscard]] bool IsFarSide(int face) const {
        const BRepAdaptor_Surface surface(Face(face), false);
        const double t = result_.thickness;
        const double tolerance = 0.02 * t + kLengthTolerance;
        for (const auto& region : result_.regions) {
            if (!region.isBend && surface.GetType() == GeomAbs_Plane) {
                const gp_Pnt p = surface.Plane().Location().Transformed(region.toFlat);
                const gp_Dir n = surface.Plane().Axis().Direction().Transformed(region.toFlat);
                if (std::abs(n.Z()) > 1.0 - 1.0e-5 && std::abs(p.Z() + t) < tolerance) {
                    return true;
                }
            }
            if (region.isBend && surface.GetType() == GeomAbs_Cylinder) {
                const gp_Cylinder cylinder = surface.Cylinder();
                const double other = region.up ? region.innerRadius + t : region.innerRadius;
                if (cylinder.Axis().IsCoaxial(region.axis, kAngleTolerance, 0.01) &&
                    std::abs(cylinder.Radius() - other) < tolerance) {
                    return true;
                }
            }
        }
        return false;
    }

    /// Follows the walls of an opening from its edge on this side of the sheet.
    struct Opening {
        std::set<int> walls;
        bool reachesFarSide = false;
        bool staysInSheet = true;
        double smallestCircle = std::numeric_limits<double>::max(); // Around the middle of the loop
    };

    Opening Follow(const SheetRegion& region, const TopoDS_Wire& loop) const {
        Opening opening;
        std::optional<gp_Pnt> center;
        std::deque<int> open;
        for (TopExp_Explorer edges(loop, TopAbs_EDGE); edges.More(); edges.Next()) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(edges.Current()));
            if (curve.GetType() == GeomAbs_Circle) {
                center = curve.Circle().Location().Transformed(region.toFlat);
            }
            const int next = Across(edges.Current(), region.faceIndex + 1);
            if (next != 0 && RegionOf(next) < 0 && opening.walls.insert(next).second) {
                open.push_back(next);
            }
        }
        while (!open.empty()) {
            const int wall = open.front();
            open.pop_front();
            for (TopExp_Explorer edges(faces_(wall), TopAbs_EDGE); edges.More(); edges.Next()) {
                const TopoDS_Edge& edge = TopoDS::Edge(edges.Current());
                if (BRep_Tool::Degenerated(edge)) {
                    continue;
                }
                const BRepAdaptor_Curve curve(edge);
                const gp_Pnt p =
                    curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())).Transformed(region.toFlat);
                const double slack = 0.02 * result_.thickness + kLengthTolerance;
                if (p.Z() > slack || p.Z() < -result_.thickness - slack) {
                    opening.staysInSheet = false;
                }
                if (center && curve.GetType() == GeomAbs_Circle) {
                    const gp_Pnt c = curve.Circle().Location().Transformed(region.toFlat);
                    if (std::hypot(c.X() - center->X(), c.Y() - center->Y()) < kLengthTolerance) {
                        opening.smallestCircle = std::min(opening.smallestCircle, curve.Circle().Radius());
                    }
                }
                const int next = Across(edge, wall);
                if (next == 0 || RegionOf(next) >= 0 || opening.walls.contains(next)) {
                    continue;
                }
                if (IsFarSide(next)) {
                    opening.reachesFarSide = true;
                    continue;
                }
                opening.walls.insert(next);
                open.push_back(next);
            }
        }
        return opening;
    }

    /// Whether the sheet itself is raised there, like in a dimple, and nothing stands on it.
    [[nodiscard]] bool IsPressed(const Opening& opening) const {
        return std::all_of(opening.walls.begin(), opening.walls.end(),
                           [&](int wall) { return DepthAt(wall) < 1.6 * result_.thickness; });
    }

    std::string FindOutline() {
        for (std::size_t number = 0; number < result_.regions.size(); ++number) {
            const auto& region = result_.regions[number];
            const int face = region.faceIndex + 1;
            const TopoDS_Wire outer = BRepTools::OuterWire(region.face);
            for (TopExp_Explorer wires(region.face, TopAbs_WIRE); wires.More(); wires.Next()) {
                const TopoDS_Wire& wire = TopoDS::Wire(wires.Current());
                std::vector<ProfileCurve> curves;
                bool isWhole = true;
                for (TopExp_Explorer edges(wire, TopAbs_EDGE); edges.More(); edges.Next()) {
                    if (IsShared(edges.Current(), face)) {
                        isWhole = false;
                        continue;
                    }
                    if (auto curve = FlattenEdge(region, TopoDS::Edge(edges.Current()))) {
                        curves.push_back(std::move(*curve));
                    }
                }
                if (wire.IsSame(outer) || !isWhole || region.isBend) {
                    result_.outline.insert(result_.outline.end(), curves.begin(), curves.end());
                    continue;
                }
                const Opening opening = Follow(region, wire);
                for (const int wall : opening.walls) {
                    result_.walls.try_emplace(wall - 1, static_cast<int>(number));
                }
                if (!opening.reachesFarSide && !opening.staysInSheet && !IsPressed(opening)) {
                    return kNotASheet; // Something stands on the sheet, such as a rib.
                }
                if (!opening.reachesFarSide || !opening.staysInSheet) {
                    formFaces_.insert(opening.walls.begin(), opening.walls.end());
                    result_.forms.insert(result_.forms.end(), curves.begin(), curves.end());
                    continue;
                }
                const bool isCircle = curves.size() == 1 && curves.front().kind == SketchCurveKind::Circle;
                if (isCircle && opening.smallestCircle < curves.front().radius - kLengthTolerance) {
                    result_.forms.push_back(curves.front()); // The wide end of a countersink
                    curves.front().radius = opening.smallestCircle;
                }
                result_.outline.insert(result_.outline.end(), curves.begin(), curves.end());
            }
        }
        return {};
    }

    /// Everything that is not part of the sheet would be missing in the flat pattern.
    std::string CheckRest() {
        BRep_Builder builder;
        TopoDS_Compound sheet;
        builder.MakeCompound(sheet);
        ShapeMap known;
        ShapeMap ofForms;
        for (int i = 1; i <= faces_.Extent(); ++i) {
            if (RegionOf(i) >= 0 || formFaces_.contains(i)) {
                builder.Add(sheet, faces_(i));
            }
            if (RegionOf(i) >= 0 || IsFarSide(i)) {
                TopExp::MapShapes(faces_(i), TopAbs_VERTEX, known);
            } else if (formFaces_.contains(i)) {
                TopExp::MapShapes(faces_(i), TopAbs_VERTEX, ofForms);
            }
        }
        const ShapeMap vertices = SubShapes(result_.solid, TopAbs_VERTEX);
        for (int i = 1; i <= vertices.Extent(); ++i) {
            if (known.Contains(vertices(i)) || ofForms.Contains(vertices(i))) {
                continue;
            }
            const BRepExtrema_DistShapeShape distance(vertices(i), sheet);
            if (!distance.IsDone() || distance.Value() > 1.45 * result_.thickness) {
                return kNotASheet;
            }
        }
        return {};
    }
};

// --- Flat pattern ---

bool SamePoint(const Vec2& a, const Vec2& b) {
    return Distance(a, b) < 10.0 * kLengthTolerance;
}

/// Puts the ends of lines and splines exactly on the ends that they meet. Edges of a solid may miss
/// their corner by a little where a slanted cut goes through a bend.
void CloseGaps(std::vector<ProfileCurve>& curves) {
    constexpr double kLargestGap = 1.0e-4;
    const auto canMove = [](const ProfileCurve& c) {
        return c.kind == SketchCurveKind::Line || c.kind == SketchCurveKind::Spline;
    };
    const auto tips = [](ProfileCurve& c) -> std::vector<Vec2*> {
        if (c.kind == SketchCurveKind::Circle || c.points.size() < 2) {
            return {};
        }
        return {c.kind == SketchCurveKind::Arc ? &c.points[1] : &c.points.front(), &c.points.back()};
    };
    for (std::size_t i = 0; i < curves.size(); ++i) {
        if (!canMove(curves[i])) {
            continue;
        }
        for (Vec2* tip : tips(curves[i])) {
            const Vec2* nearest = nullptr;
            double gap = kLargestGap;
            for (std::size_t j = 0; j < curves.size(); ++j) {
                for (const Vec2* other : i == j ? std::vector<Vec2*>{} : tips(curves[j])) {
                    if (Distance(*tip, *other) < gap) {
                        gap = Distance(*tip, *other);
                        nearest = other;
                    }
                }
            }
            if (nearest) {
                *tip = *nearest;
            }
        }
    }
}

/// Joins lines that go on in the same direction, where nothing else ends between them.
void JoinLines(std::vector<ProfileCurve>& curves) {
    const auto isLine = [](const ProfileCurve& c) { return c.kind == SketchCurveKind::Line; };
    for (std::size_t i = 0; i < curves.size(); ++i) {
        for (std::size_t j = 0; isLine(curves[i]) && j < curves.size(); ++j) {
            if (i == j || !isLine(curves[j])) {
                continue;
            }
            auto& a = curves[i].points;
            auto b = curves[j].points;
            if (SamePoint(a[0], b[0]) || SamePoint(a[0], b[1])) {
                std::swap(a[0], a[1]);
            }
            if (SamePoint(a[1], b[1])) {
                std::swap(b[0], b[1]);
            }
            if (!SamePoint(a[1], b[0])) {
                continue;
            }
            const double du = a[1].u - a[0].u;
            const double dv = a[1].v - a[0].v;
            const double eu = b[1].u - b[0].u;
            const double ev = b[1].v - b[0].v;
            const double size = std::hypot(du, dv) * std::hypot(eu, ev);
            if (du * eu + dv * ev <= 0.0 || std::abs(du * ev - dv * eu) > 1.0e-5 * size) {
                continue;
            }
            a[1] = b[1];
            curves.erase(curves.begin() + static_cast<std::ptrdiff_t>(j));
            if (j < i) {
                --i;
            }
            j = static_cast<std::size_t>(-1); // Start over with the longer line
        }
    }
}

} // namespace

gp_Vec2d AlongBend(const SheetRegion& bend) {
    return {-bend.out.Y(), bend.out.X()};
}

std::vector<int> NumberBends(const std::vector<SheetRegion>& regions) {
    std::vector<int> numbers;
    std::vector<const SheetRegion*> bends;
    for (const auto& region : regions) {
        if (!region.isBend) {
            numbers.push_back(-1);
            continue;
        }
        const auto same = std::find_if(bends.begin(), bends.end(), [&](const SheetRegion* other) {
            return other->axis.IsCoaxial(region.axis, kAngleTolerance, 0.01) &&
                   std::abs(other->angle - region.angle) < kAngleTolerance &&
                   std::abs(other->innerRadius - region.innerRadius) < kLengthTolerance;
        });
        numbers.push_back(static_cast<int>(same - bends.begin()));
        if (same == bends.end()) {
            bends.push_back(&region);
        }
    }
    return numbers;
}

std::vector<std::pair<double, double>> MiddleSpans(const SheetRegion& bend) {
    const gp_Pnt start = bend.Flatten(bend.start);
    const gp_Vec2d along = AlongBend(bend);
    const double half = 0.5 * bend.angle * bend.neutralRadius;
    const auto across = [&](const gp_Pnt& p) {
        return (p.X() - start.X()) * bend.out.X() + (p.Y() - start.Y()) * bend.out.Y() - half;
    };
    const auto position = [&](const gp_Pnt& p) {
        return (p.X() - start.X()) * along.X() + (p.Y() - start.Y()) * along.Y();
    };
    std::vector<double> crossings;
    for (TopExp_Explorer edges(bend.face, TopAbs_EDGE); edges.More(); edges.Next()) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges.Current()));
        const int steps = curve.GetType() == GeomAbs_Line ? 1 : 32;
        gp_Pnt before;
        for (int i = 0; i <= steps; ++i) {
            const double t = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / steps;
            const gp_Pnt here = bend.Flatten(curve.Value(t));
            if (i > 0 && (across(before) < 0.0) != (across(here) < 0.0)) {
                const double part = across(before) / (across(before) - across(here));
                crossings.push_back(position(before) + part * (position(here) - position(before)));
            }
            before = here;
        }
    }
    std::sort(crossings.begin(), crossings.end());
    std::vector<std::pair<double, double>> spans;
    for (std::size_t i = 0; i + 1 < crossings.size(); i += 2) {
        if (crossings[i + 1] - crossings[i] > kLengthTolerance) {
            spans.emplace_back(crossings[i], crossings[i + 1]);
        }
    }
    return spans;
}

namespace {

template <typename Change>
void ForEachPoint(FlatPattern& pattern, const Change& change) {
    for (auto* curves : {&pattern.outline, &pattern.forms}) {
        for (auto& curve : *curves) {
            std::for_each(curve.points.begin(), curve.points.end(), change);
        }
    }
    for (auto& bend : pattern.bends) {
        for (auto& [a, b] : bend.lines) {
            change(a);
            change(b);
        }
    }
    for (auto& punch : pattern.punches) {
        std::for_each(punch.places.begin(), punch.places.end(), change);
    }
}

} // namespace

std::optional<ProfileCurve> FlattenEdge(const SheetRegion& region, const TopoDS_Edge& edge) {
    if (BRep_Tool::Degenerated(edge)) {
        return std::nullopt;
    }
    const BRepAdaptor_Curve curve(edge);
    const double t1 = curve.FirstParameter();
    const double t2 = curve.LastParameter();
    const auto at = [&](double part) { return Flat(region.Flatten(curve.Value(t1 + (t2 - t1) * part))); };

    ProfileCurve flat;
    const bool isCircle = curve.GetType() == GeomAbs_Circle;
    const bool acrossBend = region.isBend && isCircle &&
                            curve.Circle().Axis().IsParallel(region.axis, kAngleTolerance);
    if (curve.GetType() == GeomAbs_Line || acrossBend) {
        flat.points = {at(0.0), at(1.0)};
        return Distance(flat.points[0], flat.points[1]) > 1.0e-7 ? std::optional(flat) : std::nullopt;
    }
    if (isCircle && !region.isBend) {
        const Vec2 center = Flat(region.Flatten(curve.Circle().Location()));
        if (t2 - t1 > 2.0 * std::numbers::pi - 1.0e-6) {
            flat.kind = SketchCurveKind::Circle;
            flat.points = {center};
            flat.radius = curve.Circle().Radius();
            return flat;
        }
        flat.kind = SketchCurveKind::Arc;
        const bool ccw = curve.Circle().Axis().Direction().Transformed(region.toFlat).Z() > 0.0;
        flat.points = {center, at(ccw ? 0.0 : 1.0), at(ccw ? 1.0 : 0.0)};
        return flat;
    }
    flat.kind = SketchCurveKind::Spline;
    constexpr int kSteps = 24;
    for (int i = 0; i <= kSteps; ++i) {
        flat.points.push_back(at(static_cast<double>(i) / kSteps));
    }
    return flat;
}

kernel::Result<DevelopmentPtr> SheetMetalEngine::Develop(
    const kernel::Shape& sheet, const UnfoldOptions& options) {
    using Out = kernel::Result<DevelopmentPtr>;
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    if (solid.IsNull()) {
        return Out::Failure("Only a body that is one solid piece can be unfolded");
    }
    if (options.kFactor < 0.0 || options.kFactor > 1.0) {
        return Out::Failure("The K-factor must be from 0 to 1");
    }
    return Guarded("The sheet could not be unfolded", [&] { return Developer(solid, options).Run(); });
}

kernel::Result<FlatPattern> SheetMetalEngine::MakeFlatPattern(const DevelopmentPtr& development) {
    using Out = kernel::Result<FlatPattern>;
    if (!development) {
        return Out::Failure("There is nothing to unfold");
    }
    const SheetDevelopment& sheet = *development;
    return Guarded("The flat pattern could not be made", [&] {
        FlatPattern pattern;
        pattern.thicknessMm = sheet.thickness;
        pattern.outline = sheet.outline;
        pattern.forms = sheet.forms;
        CloseGaps(pattern.outline);
        JoinLines(pattern.outline);

        const std::vector<int> numbers = NumberBends(sheet.regions);
        for (std::size_t i = 0; i < sheet.regions.size(); ++i) {
            const auto& region = sheet.regions[i];
            pattern.areaMm2 += AreaOf(region.face) *
                               (region.isBend ? region.neutralRadius / (region.up ? region.innerRadius
                                                                                  : region.innerRadius + sheet.thickness)
                                              : 1.0);
            if (!region.isBend) {
                continue;
            }
            const auto bend = static_cast<std::size_t>(numbers[i]);
            if (bend == pattern.bends.size()) {
                FlatBend row;
                row.id = "bend_" + std::to_string(bend + 1);
                row.faceIndex = region.faceIndex;
                row.angleDeg = region.angle * 180.0 / std::numbers::pi;
                row.radiusMm = region.innerRadius;
                row.kFactor = sheet.kFactor;
                row.bendAllowanceMm =
                    ComputeBendAllowance(row.radiusMm, sheet.thickness, row.angleDeg, row.kFactor);
                row.bendDeductionMm =
                    ComputeBendDeduction(row.radiusMm, sheet.thickness, row.angleDeg, row.kFactor);
                row.up = region.up;
                pattern.bends.push_back(std::move(row));
            }
            const Vec2 start = Flat(region.Flatten(region.start));
            const gp_Vec2d along = AlongBend(region);
            const double half = 0.5 * region.angle * region.neutralRadius;
            const auto at = [&](double s) {
                return Vec2{start.u + region.out.X() * half + along.X() * s, start.v + region.out.Y() * half + along.Y() * s};
            };
            for (const auto& [from, to] : MiddleSpans(region)) {
                pattern.bends[bend].lines.emplace_back(at(from), at(to));
            }
        }

        pattern.lostMarks = sheet.lostMarks;
        for (std::size_t m = 0; m < sheet.marks.size(); ++m) {
            const auto& mark = sheet.marks[m];
            FlatBend row;
            row.id = mark.id;
            row.angleDeg = mark.angleDeg;
            row.radiusMm = mark.radiusMm;
            row.kFactor = sheet.kFactor;
            row.up = mark.up;
            row.isMark = true;
            for (const auto& line : sheet.placedMarks) {
                if (line.mark == static_cast<int>(m)) {
                    const auto& region = sheet.regions[static_cast<std::size_t>(line.region)];
                    row.lines.emplace_back(Flat(region.Flatten(line.from)), Flat(region.Flatten(line.to)));
                }
            }
            pattern.bends.push_back(std::move(row)); // Also without lines, because SheetMotion counts them too
        }

        for (std::size_t p = 0; p < sheet.punches.size(); ++p) {
            FlatPunch row{sheet.punches[p], {}};
            for (const auto& placed : sheet.placedPunches) {
                if (placed.punch == static_cast<int>(p)) {
                    row.places.push_back(Flat(sheet.regions[static_cast<std::size_t>(placed.region)].Flatten(placed.at)));
                }
            }
            if (!row.places.empty()) {
                pattern.punches.push_back(std::move(row));
            }
        }

        // Pieces that land on each other cross in the outline or enclose less than their own area.
        const auto faces = kernel::MakeProfileFaces(pattern.outline, kernel::Plane3{});
        if (!faces) {
            return Out::Failure("The outline of the flat pattern is not closed: " + faces.error);
        }
        const double enclosed = AreaOf(kernel::OcctShape(faces.value));
        const int pieces = SubShapes(kernel::OcctShape(faces.value), TopAbs_FACE).Extent();
        if (pieces != 1 || enclosed < pattern.areaMm2 * (1.0 - 2.0e-3)) {
            return Out::Failure("Parts of the sheet would lie on each other when it is unfolded");
        }
        pattern.areaMm2 = enclosed;

        // The longest straight side goes along X.
        double longest = 0.0;
        double turn = 0.0;
        for (const auto& curve : pattern.outline) {
            if (curve.kind != SketchCurveKind::Line) {
                continue;
            }
            const double du = curve.points[1].u - curve.points[0].u;
            const double dv = curve.points[1].v - curve.points[0].v;
            const double length = std::hypot(du, dv);
            if (length > longest * (1.0 + 1.0e-6)) {
                longest = length;
                turn = -std::atan2(dv, du);
            }
        }
        while (turn > std::numbers::pi / 2.0 - 1.0e-6) {
            turn -= std::numbers::pi;
        }
        while (turn <= -std::numbers::pi / 2.0 - 1.0e-6) {
            turn += std::numbers::pi;
        }
        const double c = std::cos(turn);
        const double s = std::sin(turn);
        ForEachPoint(pattern, [&](Vec2& p) { p = {c * p.u - s * p.v, s * p.u + c * p.v}; });
        Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        Vec2 high{-low.u, -low.v};
        for (const auto& curve : pattern.outline) {
            for (const auto& p : kernel::SampleCurve(curve, 180)) {
                low = {std::min(low.u, p.u), std::min(low.v, p.v)};
                high = {std::max(high.u, p.u), std::max(high.v, p.v)};
            }
        }
        ForEachPoint(pattern, [&](Vec2& p) { p = {p.u - low.u, p.v - low.v}; });
        pattern.lengthMm = high.u - low.u;
        pattern.widthMm = high.v - low.v;
        const gp_Trsf back = sheet.regions.front().toFlat.Inverted();
        const gp_Pnt corner = gp_Pnt(c * low.u + s * low.v, c * low.v - s * low.u, 0.0).Transformed(back);
        const gp_Dir normal = gp_Dir(0.0, 0.0, 1.0).Transformed(back);
        const gp_Dir x = gp_Dir(c, -s, 0.0).Transformed(back);
        pattern.place = {{corner.X(), corner.Y(), corner.Z()}, {normal.X(), normal.Y(), normal.Z()}, {x.X(), x.Y(), x.Z()}};
        return Out::Success(std::move(pattern));
    });
}

} // namespace spark3d::sheetmetal
