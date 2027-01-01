// Lays the faces of a sheet side by side in one plane.
#include "sheet_developer.hpp"

#include "sheet_development.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::sheetmetal {

SheetDeveloper::SheetDeveloper(const TopoDS_Solid& solid, const UnfoldOptions& options)
    : options_(options) {
    result_.solid = solid;
    result_.kFactor = options.kFactor;
    faces_ = SubShapes(solid, TopAbs_FACE);
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, edgeFaces_);
    regionOf_.assign(static_cast<std::size_t>(faces_.Extent()) + 1, -1);
}

kernel::Result<DevelopmentPtr> SheetDeveloper::Run() {
    using Out = kernel::Result<DevelopmentPtr>;
    for (const auto step : {&SheetDeveloper::PlaceFirst, &SheetDeveloper::Spread, &SheetDeveloper::FindOutline,
                            &SheetDeveloper::CheckRest, &SheetDeveloper::PlaceMarks, &SheetDeveloper::PlacePunches}) {
        const std::string problem = (this->*step)();
        if (!problem.empty()) {
            return Out::Failure(problem);
        }
    }
    return Out::Success(std::make_shared<const SheetDevelopment>(std::move(result_)));
}

const TopoDS_Face& SheetDeveloper::Face(int i) const { return TopoDS::Face(faces_(i)); }

int SheetDeveloper::RegionOf(int face) const { return regionOf_[static_cast<std::size_t>(face)]; }

std::string SheetDeveloper::PlaceFirst() {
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

double SheetDeveloper::DepthAt(int face) const {
    const auto inside = face >= 1 ? PointInside(Face(face)) : std::nullopt;
    return inside ? MaterialDepth(result_.solid, inside->point, inside->normal.Reversed())
                  : std::numeric_limits<double>::max();
}

std::string SheetDeveloper::PlaceRolled(int face) {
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

void SheetDeveloper::AddRegion(int face, SheetRegion region) {
    region.face = Face(face);
    region.faceIndex = face - 1;
    regionOf_[static_cast<std::size_t>(face)] = static_cast<int>(result_.regions.size());
    result_.regions.push_back(std::move(region));
}

int SheetDeveloper::Across(const TopoDS_Shape& edge, int face) const {
    for (const auto& other : edgeFaces_.FindFromKey(edge)) {
        const int index = faces_.FindIndex(other);
        if (index != face) {
            return index;
        }
    }
    return 0;
}

bool SheetDeveloper::RunsOn(int from, int to, const gp_Pnt& middle) const {
    const auto a = NormalAt(Face(from), middle);
    const auto b = NormalAt(Face(to), middle);
    return a && b && a->Angle(*b) < kAngleTolerance;
}

std::string SheetDeveloper::Spread() {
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

std::optional<SheetRegion> SheetDeveloper::MakeBend(int face, const TopoDS_Edge& edge, const BRepAdaptor_Curve& line,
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

TopAbs_Orientation SheetDeveloper::OrientationIn(const TopoDS_Face& face, const TopoDS_Shape& edge) {
    for (TopExp_Explorer edges(face, TopAbs_EDGE); edges.More(); edges.Next()) {
        if (edges.Current().IsSame(edge)) {
            return edges.Current().Orientation();
        }
    }
    return TopAbs_EXTERNAL;
}

} // namespace spark3d::sheetmetal
