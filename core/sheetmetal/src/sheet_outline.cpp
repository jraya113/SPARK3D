// The outline of the flat sheet, its openings, and lines and punches for forming.
#include "sheet_developer.hpp"

#include "sheet_development.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Cylinder.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::sheetmetal {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;

int SheetDeveloper::SideOf(const SheetRegion& region, const gp_Pnt& point) const {
    if (region.isBend) {
        return 0;
    }
    const double tolerance = 0.02 * result_.thickness + kLengthTolerance;
    gp_Pnt flat = point.Transformed(region.toFlat);
    const int side = std::abs(flat.Z()) < tolerance ? 1 : std::abs(flat.Z() + result_.thickness) < tolerance ? -1
                                                                                                             : 0;
    if (side == 0) {
        return 0;
    }
    flat.SetZ(0.0);
    const BRepClass_FaceClassifier place(region.face, flat.Transformed(region.toFlat.Inverted()), kLengthTolerance);
    return place.State() == TopAbs_IN || place.State() == TopAbs_ON ? side : 0;
}

std::string SheetDeveloper::PlaceMarks() {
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

std::string SheetDeveloper::PlacePunches() {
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

bool SheetDeveloper::IsShared(const TopoDS_Shape& edge, int face) const {
    const int next = Across(edge, face);
    if (next == 0 || RegionOf(next) < 0) {
        return false;
    }
    const BRepAdaptor_Curve curve(TopoDS::Edge(edge));
    return RunsOn(face, next, curve.Value(0.5 * (curve.FirstParameter() + curve.LastParameter())));
}

bool SheetDeveloper::IsFarSide(int face) const {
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

SheetDeveloper::Opening SheetDeveloper::Follow(const SheetRegion& region, const TopoDS_Wire& loop) const {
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

bool SheetDeveloper::IsPressed(const Opening& opening) const {
    return std::all_of(opening.walls.begin(), opening.walls.end(),
                       [&](int wall) { return DepthAt(wall) < 1.6 * result_.thickness; });
}

std::string SheetDeveloper::FindOutline() {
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

std::string SheetDeveloper::CheckRest() {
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

} // namespace spark3d::sheetmetal
