#include "sheet_bends.hpp"

#include "geometry.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp_Face.hxx>
#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::recognition {

namespace {

constexpr double kNear = 2.0e-3;
constexpr double kFarthest = 15.0; // Between an edge and a bend, times the thickness of the sheet

struct Flat {
    gp_Dir normal; // Out of the sheet
    double area = 0.0;
};

std::optional<Flat> FlatOf(const TopoDS_Shape& shape) {
    const TopoDS_Face& face = TopoDS::Face(shape);
    const BRepAdaptor_Surface surface(face);
    if (surface.GetType() != GeomAbs_Plane) {
        return std::nullopt;
    }
    gp_Dir normal = surface.Plane().Axis().Direction();
    if (!surface.Plane().Direct()) {
        normal.Reverse();
    }
    if (face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    return Flat{normal, AreaOf(face)};
}

/// Whether a round face is hollow, like the inside of a bend.
bool IsHollow(const TopoDS_Face& face, const BRepAdaptor_Surface& surface) {
    gp_Pnt at;
    gp_Vec normal;
    BRepGProp_Face(face).Normal(0.5 * (surface.FirstUParameter() + surface.LastUParameter()),
                                0.5 * (surface.FirstVParameter() + surface.LastVParameter()), at, normal);
    const gp_Lin axis(surface.Cylinder().Axis());
    const gp_Pnt foot = axis.Location().Translated(gp_Vec(axis.Direction()) * Along(axis.Direction(), at) -
                                                   gp_Vec(axis.Direction()) * Along(axis.Direction(), axis.Location()));
    return normal.Dot(gp_Vec(at, foot)) > 0.0;
}

} // namespace

std::vector<SheetBend> BendsIn(const TopoDS_Shape& part, double radius) {
    std::vector<SheetBend> out;
    const ShapeMap faces = SubShapes(part, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces.FindKey(i));
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Cylinder || std::abs(surface.Cylinder().Radius() - radius) > kNear ||
            surface.LastUParameter() - surface.FirstUParameter() > 6.2 || !IsHollow(face, surface)) {
            continue;
        }
        const gp_Lin axis(surface.Cylinder().Axis());
        const Extent extent = ExtentAlong(face, axis.Direction());
        const double zero = Along(axis.Direction(), axis.Location());
        const SheetBend bend{axis, extent.low - zero, extent.high - zero};
        const auto same = std::find_if(out.begin(), out.end(), [&](const SheetBend& other) {
            if (!AreParallel(other.axis.Direction(), axis.Direction()) || other.axis.Distance(axis.Location()) > kNear) {
                return false;
            }
            // Only a hole or a cut may lie between two pieces of one bend.
            const double sign = other.axis.Direction().Dot(axis.Direction()) > 0.0 ? 1.0 : -1.0;
            const double shift = Along(other.axis.Direction(), axis.Location()) - Along(other.axis.Direction(), other.axis.Location());
            const double low = shift + std::min(sign * bend.low, sign * bend.high);
            const double high = shift + std::max(sign * bend.low, sign * bend.high);
            return std::max(low, other.low) - std::min(high, other.high) < 0.0; // They overlap
        });
        if (same == out.end()) {
            out.push_back(bend);
        }
    }
    return out;
}

std::vector<FlangePlace> FlangePlacesOn(
    const TopoDS_Shape& sheet, const std::vector<document::EdgeRef>& edges, const std::vector<SheetBend>& bends,
    double thickness, double radius, double angle) {
    std::vector<FlangePlace> out;
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> around;
    TopExp::MapShapesAndAncestors(sheet, TopAbs_EDGE, TopAbs_FACE, around);
    const ShapeMap all = SubShapes(sheet, TopAbs_EDGE);
    const double back = std::tan(0.5 * angle);
    const std::pair<sheetmetal::BendPosition, double> positions[] = {
        {sheetmetal::BendPosition::FromEdge, 0.0},
        {sheetmetal::BendPosition::MaterialInside, -(radius + thickness) * back},
        {sheetmetal::BendPosition::MaterialOutside, -radius * back}};
    for (const auto& edge : edges) {
        if (edge.info.curveType != kernel::EdgeCurveType::Line || edge.currentIndex < 0 || edge.currentIndex >= all.Extent()) {
            continue;
        }
        const TopoDS_Shape& shape = all.FindKey(edge.currentIndex + 1);
        if (!around.Contains(shape) || around.FindFromKey(shape).Extent() != 2) {
            continue;
        }
        auto one = FlatOf(around.FindFromKey(shape).First());
        auto two = FlatOf(around.FindFromKey(shape).Last());
        if (!one || !two || !ArePerpendicular(one->normal, two->normal)) {
            continue;
        }
        const gp_Pnt start(edge.info.start.x, edge.info.start.y, edge.info.start.z);
        const gp_Pnt end(edge.info.end.x, edge.info.end.y, edge.info.end.z);
        if (start.Distance(end) < Precision::Confusion()) {
            continue;
        }
        const gp_Dir way(gp_Vec(start, end));
        // A narrow wall can be smaller than the side of the sheet, so both faces are tried as the sheet.
        for (int turn = 0; turn < 2; ++turn, std::swap(one, two)) {
            for (const auto& bend : bends) {
                if (!AreParallel(bend.axis.Direction(), way)) {
                    continue;
                }
                const gp_Vec to(start, bend.axis.Location());
                if (std::abs(to.Dot(gp_Vec(one->normal)) - radius) > kNear) {
                    continue;
                }
                const double shift = to.Dot(gp_Vec(two->normal));
                const auto position = std::find_if(std::begin(positions), std::end(positions),
                                                   [&](const auto& p) { return std::abs(p.second - shift) < kNear; });
                const bool isAway = position == std::end(positions);
                if (isAway && (shift < kNear || shift > kFarthest * thickness)) {
                    continue;
                }
                const double zero = Along(way, bend.axis.Location()) - Along(way, start);
                const double sign = bend.axis.Direction().Dot(way) > 0.0 ? 1.0 : -1.0;
                const double from = zero + std::min(sign * bend.low, sign * bend.high);
                const double until = zero + std::max(sign * bend.low, sign * bend.high);
                if (until < kNear || from > edge.info.length - kNear) {
                    continue;
                }
                out.push_back({edge.id, isAway ? sheetmetal::BendPosition::FromEdge : position->first, edge.info.length, from, until,
                               isAway ? shift : 0.0, start, way, one->normal, two->normal});
            }
        }
    }
    return out;
}

} // namespace spark3d::recognition
