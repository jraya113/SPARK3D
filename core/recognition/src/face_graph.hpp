#pragma once

#include "geometry.hpp"

#include <GeomAbs_CurveType.hxx>
#include <GeomAbs_SurfaceType.hxx>

namespace spark3d::recognition {

struct GraphFace {
    TopoDS_Face face;
    GeomAbs_SurfaceType type = GeomAbs_OtherSurface;
    gp_Dir normal;  // Outward, in the middle of the face
    gp_Pnt middle;  // On the surface, near the center of the parameters
    gp_Pnt center;  // Of a sphere, or a point on the axis
    gp_Dir axis;    // Of a cylinder, cone or torus
    double radius = 0.0;    // Cylinder, sphere, and the small radius of a torus
    double angle = 0.0;     // How far the face reaches around its axis. For a torus, around its tube
    bool closed = false;    // Goes all the way around its axis
    bool concave = false;   // Round faces: the material lies outside
    double area = 0.0;
    std::vector<int> edges; // Without seams
};

struct GraphEdge {
    TopoDS_Edge edge;
    int faces[2] = {-1, -1};
    GeomAbs_CurveType type = GeomAbs_OtherCurve;
    gp_Dir direction;    // Of a line, or the axis of a circle
    gp_Pnt center;       // Of a circle
    double radius = 0.0; // Of a circle
    bool closed = false;
    bool smooth = false; // The faces meet without a corner
    bool convex = false; // Only when not smooth
    double length = 0.0;
    gp_Pnt middle;
    gp_Dir normals[2]; // Outward, of the two faces at the middle of the edge

    [[nodiscard]] int Other(int face) const { return faces[0] == face ? faces[1] : faces[0]; }
    [[nodiscard]] const gp_Dir& NormalOf(int face) const { return normals[faces[0] == face ? 0 : 1]; }
};

/// The faces of a solid and how they meet. The indices are those of the kernel.
struct FaceGraph {
    explicit FaceGraph(const TopoDS_Shape& solid);

    std::vector<GraphFace> faces;
    std::vector<GraphEdge> edges;

    [[nodiscard]] const GraphFace& Face(int i) const { return faces[static_cast<std::size_t>(i)]; }
    [[nodiscard]] const GraphEdge& Edge(int i) const { return edges[static_cast<std::size_t>(i)]; }
    [[nodiscard]] int Count() const { return static_cast<int>(faces.size()); }
};

/// Splits a set of faces into groups that touch each other.
[[nodiscard]] std::vector<std::vector<int>> ConnectedGroups(const FaceGraph& graph, const std::vector<int>& faces);

} // namespace spark3d::recognition
