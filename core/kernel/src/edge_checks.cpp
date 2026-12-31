#include "edge_checks.hpp"

#include "kernel_helpers.hpp"
#include "shell_bodies.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace spark3d::kernel::detail {

namespace {

/// The angle between the directions of the two faces, greater than zero where the edge sticks out and less than zero in a
/// corner. Nothing where the direction cannot be told.
std::optional<double> TurnAt(const TopoDS_Edge& edge, const ShapeList& faces, double parameter) {
    gp_Pnt point;
    gp_Vec along;
    BRepAdaptor_Curve(edge).D1(parameter, point, along);
    std::vector<gp_Vec> normals;
    for (const TopoDS_Shape& shape : faces) {
        const TopoDS_Face& face = TopoDS::Face(shape);
        double first = 0.0;
        double last = 0.0;
        const auto curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
        if (curve.IsNull()) {
            return std::nullopt;
        }
        const gp_Pnt2d at = curve->Value(parameter);
        gp_Vec u;
        gp_Vec v;
        BRepAdaptor_Surface(face, false).D1(at.X(), at.Y(), point, u, v);
        const gp_Vec normal = u.Crossed(v);
        if (normal.Magnitude() < gp::Resolution()) {
            return std::nullopt;
        }
        normals.push_back(face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal);
    }
    // The material lies left of a border as its face sees it.
    for (TopExp_Explorer border(faces.First(), TopAbs_EDGE); border.More(); border.Next()) {
        if (border.Current().IsSame(edge)) {
            const double side = normals[0].Crossed(normals[1]).Dot(along);
            const bool sticksOut = (side > 0.0) == (border.Current().Orientation() != TopAbs_REVERSED);
            return sticksOut ? normals[0].Angle(normals[1]) : -normals[0].Angle(normals[1]);
        }
    }
    return std::nullopt;
}

/// The least and the most volume that work on the edges may add.
struct Expected {
    double least = 0.0;
    double most = 0.0;
};

bool AddEdge(const TopoDS_Edge& given, const ShapeList& faces, const CrossSection& section, Expected& sum) {
    constexpr int kPieces = 8;
    // A round edge can gain more on its outer side than its length says.
    constexpr double kSpare = 2.0;
    const TopoDS_Edge edge = TopoDS::Edge(given.Oriented(TopAbs_FORWARD));
    const BRepAdaptor_Curve curve(edge);
    const double step = (curve.LastParameter() - curve.FirstParameter()) / kPieces;
    for (int i = 0; i < kPieces; ++i) {
        const double parameter = curve.FirstParameter() + (i + 0.5) * step;
        const auto turn = TurnAt(edge, faces, parameter);
        if (!turn) {
            return false;
        }
        const double area = section(std::abs(*turn));
        if (area < 0.0) {
            return false;
        }
        gp_Pnt point;
        gp_Vec along;
        curve.D1(parameter, point, along);
        const double volume = kSpare * area * along.Magnitude() * step;
        (*turn > 0.0 ? sum.least : sum.most) += *turn > 0.0 ? -volume : volume;
    }
    return true;
}

} // namespace

double RoundCrossSection(double turn, double radius) {
    constexpr double kFlat = 3.0; // Radians. Nearly folded faces have no useful limit.
    return turn > kFlat ? -1.0 : radius * radius * (std::tan(0.5 * turn) - 0.5 * turn);
}

bool ChangesOnlyEdges(
    const TopoDS_Shape& body, const BRepFilletAPI_LocalOperation& work, const TopoDS_Shape& made, double size,
    const CrossSection& section) {
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, neighbours);
    Expected sum;
    double atEnds = 0.0;
    for (int contour = 1; contour <= work.NbContours(); ++contour) {
        // Where the edges end, the faces there are extended or cut a little further.
        atEnds += work.Closed(contour) ? 0.0 : 50.0 * size * size * size;
        for (int i = 1; i <= work.NbEdges(contour); ++i) {
            const TopoDS_Edge& edge = work.Edge(contour, i);
            const ShapeList* faces = neighbours.Seek(edge);
            if (faces == nullptr || faces->Extent() != 2 || !AddEdge(edge, *faces, section, sum)) {
                return true; // Nothing to compare with
            }
        }
    }
    const double before = VolumeOf(body);
    const double change = VolumeOf(made) - before;
    const double spare = 1.0e-6 * before + atEnds;
    return change >= sum.least - spare && change <= sum.most + spare;
}

std::optional<Result<Shape>> OnMergedFaces(
    const Shape& solid, const std::vector<int>& edges, TopologyHistory* history, const EdgeWork& work) {
    if (solid.IsNull()) {
        return std::nullopt;
    }
    try {
        const std::vector<int> groups(static_cast<std::size_t>(SubShapeCount(UnwrapShape(solid), TopAbs_FACE)), 0);
        const auto merged = MergeFaces(solid, groups);
        if (!merged) {
            return std::nullopt;
        }
        std::vector<int> now;
        for (const int edge : edges) {
            if (edge < 0 || static_cast<std::size_t>(edge) >= merged->history.edges.size() ||
                merged->history.edges[static_cast<std::size_t>(edge)].empty()) {
                return std::nullopt;
            }
            const auto& images = merged->history.edges[static_cast<std::size_t>(edge)];
            now.insert(now.end(), images.begin(), images.end());
        }
        std::sort(now.begin(), now.end());
        now.erase(std::unique(now.begin(), now.end()), now.end());
        TopologyHistory step;
        auto made = work(merged->shape, now, history != nullptr ? &step : nullptr);
        if (made && history != nullptr) {
            *history = JoinHistories(merged->history, step);
        }
        return made;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

} // namespace spark3d::kernel::detail
