#include "pick_shapes.hpp"

#include "display_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <unordered_set>

namespace spark3d::viewport {

Point ToPoint(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}

Point Moved(const Point& p, const gp_Trsf* move) {
    return move ? ToPoint(gp_Pnt(p[0], p[1], p[2]).Transformed(*move)) : p;
}

MeshHit CastRayAtMesh(const TopoDS_Shape& mesh, const gp_Lin& ray, double from, double to) {
    MeshHit hit;
    hit.distance = to;
    const gp_XYZ start = ray.Location().XYZ();
    const gp_XYZ along = ray.Direction().XYZ();
    int crossings = 0;
    int index = 0;
    for (TopExp_Explorer it(mesh, TopAbs_FACE); it.More(); it.Next(), ++index) {
        TopLoc_Location place;
        const auto triangles = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), place);
        for (int i = 1; !triangles.IsNull() && i <= triangles->NbTriangles(); ++i) {
            std::array<int, 3> corners{};
            triangles->Triangle(i).Get(corners[0], corners[1], corners[2]);
            const auto point = [&](int corner) { return triangles->Node(corner).Transformed(place).XYZ(); };
            const gp_XYZ a = point(corners[0]);
            const gp_XYZ ab = point(corners[1]) - a;
            const gp_XYZ ac = point(corners[2]) - a;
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
            if (u < 0.0 || v < 0.0 || u + v > 1.0 || distance < from) {
                continue;
            }
            ++crossings;
            if (distance < hit.distance) {
                hit.distance = distance;
                hit.face = index;
            }
        }
    }
    hit.startsInside = crossings % 2 != 0;
    return hit;
}

PickPart PartOfFace(const TopoDS_Face& face) {
    PickPart part;
    TopLoc_Location place;
    const auto mesh = BRep_Tool::Triangulation(face, place);
    if (mesh.IsNull()) {
        return part;
    }
    part.points.reserve(static_cast<std::size_t>(mesh->NbNodes()));
    for (int i = 1; i <= mesh->NbNodes(); ++i) {
        part.points.push_back(ToPoint(mesh->Node(i).Transformed(place)));
        part.box.Add(part.points.back());
    }
    part.triangles.reserve(static_cast<std::size_t>(mesh->NbTriangles()));
    for (int i = 1; i <= mesh->NbTriangles(); ++i) {
        std::array<int, 3> corners{};
        mesh->Triangle(i).Get(corners[0], corners[1], corners[2]);
        part.triangles.push_back({corners[0] - 1, corners[1] - 1, corners[2] - 1});
    }
    return part;
}

namespace {

/// The line that an edge is drawn with.
PickPart PartOfEdge(const TopoDS_Edge& edge) {
    PickPart part;
    const auto add = [&part](const gp_Pnt& p) {
        part.points.push_back(ToPoint(p));
        part.box.Add(part.points.back());
    };
    opencascade::handle<Poly_PolygonOnTriangulation> line;
    opencascade::handle<Poly_Triangulation> mesh;
    TopLoc_Location place;
    BRep_Tool::PolygonOnTriangulation(edge, line, mesh, place);
    if (!line.IsNull() && !mesh.IsNull()) {
        for (int i = 1; i <= line->NbNodes(); ++i) {
            add(mesh->Node(line->Node(i)).Transformed(place));
        }
        return part;
    }
    if (const auto own = BRep_Tool::Polygon3D(edge, place); !own.IsNull()) {
        for (int i = 1; i <= own->NbNodes(); ++i) {
            add(own->Nodes().Value(i).Transformed(place));
        }
        return part;
    }
    try {
        // An edge of no face has no line yet.
        const BRepAdaptor_Curve curve(edge);
        const double from = curve.FirstParameter();
        const double to = curve.LastParameter();
        constexpr int kSteps = 24;
        for (int i = 0; i <= kSteps && !Precision::IsInfinite(from) && !Precision::IsInfinite(to); ++i) {
            add(curve.Value(from + (to - from) * i / kSteps));
        }
    } catch (const Standard_Failure&) {
        part = {};
    }
    return part;
}

} // namespace

std::shared_ptr<const PickShapes> MakePickShapes(const ShapeIndexedMap& faceMap, const ShapeIndexedMap& edgeMap) {
    auto shapes = std::make_shared<PickShapes>();
    // The seam of a cylinder is an edge of the shape, but no edge that is drawn.
    std::unordered_set<int> seams;
    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(i));
        shapes->faces.push_back(PartOfFace(face));
        for (TopExp_Explorer it(face, TopAbs_EDGE); it.More(); it.Next()) {
            if (BRep_Tool::IsClosed(TopoDS::Edge(it.Current()), face)) {
                seams.insert(edgeMap.FindIndex(it.Current()));
            }
        }
    }
    for (int i = 1; i <= edgeMap.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(i));
        const bool drawn = !BRep_Tool::Degenerated(edge) && !seams.contains(i) && !IsContinued(edge);
        shapes->edges.push_back(drawn ? PartOfEdge(edge) : PickPart{});
    }
    for (const auto* parts : {&shapes->faces, &shapes->edges}) {
        for (const PickPart& part : *parts) {
            if (!part.box.empty) {
                shapes->box.Add(part.box.low);
                shapes->box.Add(part.box.high);
            }
        }
    }
    return shapes;
}

bool MeetsBox(const Box& box, const gp_Lin& ray, double reach) {
    if (box.empty) {
        return false;
    }
    const Point start = ToPoint(ray.Location());
    const Point along{ray.Direction().X(), ray.Direction().Y(), ray.Direction().Z()};
    double from = 0.0;
    double to = reach;
    for (std::size_t i = 0; i < 3; ++i) {
        const double margin = 1.0e-7 * (1.0 + box.high[i] - box.low[i]);
        const double low = box.low[i] - margin - start[i];
        const double high = box.high[i] + margin - start[i];
        if (std::abs(along[i]) < 1.0e-12) {
            if (low > 0.0 || high < 0.0) {
                return false;
            }
            continue;
        }
        from = std::max(from, std::min(low / along[i], high / along[i]));
        to = std::min(to, std::max(low / along[i], high / along[i]));
    }
    return from <= to;
}

} // namespace spark3d::viewport
