#pragma once

#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace spark3d::viewport {

using ShapeIndexedMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
using Point = std::array<double, 3>;

[[nodiscard]] Point ToPoint(const gp_Pnt& p);
[[nodiscard]] Point Moved(const Point& p, const gp_Trsf* move);

/// A box around points.
struct Box {
    Point low{};
    Point high{};
    bool empty = true;

    void Add(const Point& p) {
        for (std::size_t i = 0; i < 3; ++i) {
            low[i] = empty ? p[i] : std::min(low[i], p[i]);
            high[i] = empty ? p[i] : std::max(high[i], p[i]);
        }
        empty = false;
    }
};

/// What a face or an edge is drawn with. Without points it is not drawn.
struct PickPart {
    std::vector<Point> points;
    std::vector<std::array<int, 3>> triangles; // Of a face. An edge is the line through its points.
    Box box;
};

/// The triangles and lines of a body, for what the picker of OCCT cannot do: selecting with a window
/// and through the model.
struct PickShapes {
    std::vector<PickPart> faces; // In the order of the faces of the body
    std::vector<PickPart> edges;
    Box box;
};

struct MeshHit {
    int face = -1; // Index of the nearest face, or -1
    double distance = 0.0;
    bool startsInside = false;
};

/// Where a line meets the triangles of a mesh, between two distances from its start.
[[nodiscard]] MeshHit CastRayAtMesh(const TopoDS_Shape& mesh, const gp_Lin& ray, double from, double to);
/// The triangles that a face is drawn with.
[[nodiscard]] PickPart PartOfFace(const TopoDS_Face& face);
[[nodiscard]] std::shared_ptr<const PickShapes> MakePickShapes(const ShapeIndexedMap& faceMap, const ShapeIndexedMap& edgeMap);
/// True when a line meets the box within `reach` of its start.
[[nodiscard]] bool MeetsBox(const Box& box, const gp_Lin& ray, double reach);

/// How far from its start a line first meets the triangles of a face, at a place that `counts`.
/// Negative when it does not.
template <typename Counts>
[[nodiscard]] double NearestHit(const PickPart& part, const gp_Lin& ray, double reach, const Counts& counts) {
    double nearest = -1.0;
    if (!MeetsBox(part.box, ray, reach)) {
        return nearest;
    }
    const gp_XYZ start = ray.Location().XYZ();
    const gp_XYZ along = ray.Direction().XYZ();
    const auto point = [&part](int corner) {
        const Point& p = part.points[static_cast<std::size_t>(corner)];
        return gp_XYZ(p[0], p[1], p[2]);
    };
    for (const auto& triangle : part.triangles) {
        const gp_XYZ a = point(triangle[0]);
        const gp_XYZ ab = point(triangle[1]) - a;
        const gp_XYZ ac = point(triangle[2]) - a;
        const gp_XYZ across = along.Crossed(ac);
        const double facing = ab.Dot(across);
        if (facing == 0.0) {
            continue;
        }
        const gp_XYZ offset = start - a;
        const double u = offset.Dot(across) / facing;
        const gp_XYZ turned = offset.Crossed(ab);
        const double v = along.Dot(turned) / facing;
        const double distance = ac.Dot(turned) / facing;
        if (u < 0.0 || v < 0.0 || u + v > 1.0 || distance < 0.0 || distance > reach) {
            continue;
        }
        if ((nearest < 0.0 || distance < nearest) && counts(distance)) {
            nearest = distance;
        }
    }
    return nearest;
}

} // namespace spark3d::viewport
