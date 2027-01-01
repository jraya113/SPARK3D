#pragma once

#include "solid_helpers.hpp"
#include "spark3d/kernel/edit_faces.hpp"
#include "spark3d/kernel/related_items.hpp"

#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_Curve.hxx>
#include <Geom_Surface.hxx>
#include <gp_Trsf.hxx>

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// Private to core/kernel: moves faces of a body and lets their neighbors follow.
namespace spark3d::kernel::face_moves {

inline constexpr double kExact = 1.0e-7;
inline constexpr const char* kTooFar = "The faces cannot move that far, because another face would vanish or be in the way";
inline constexpr const char* kNotAlong = "A face that goes on smoothly from these cannot follow them. Select it as well, or move them another way";

using SurfaceHandle = occ::handle<Geom_Surface>;
using CurveHandle = occ::handle<Geom_Curve>;
using FlatCurveHandle = occ::handle<Geom2d_Curve>;

/// Told to the user as it is.
struct Refused {
    const char* why;
};

gp_Trsf TrsfOf(const FaceMotion& motion);

/// Where a surface is closest to a point, and which way it faces there.
struct Foot {
    gp_Pnt at;
    gp_Vec normal; // Of the surface, not of the face. Null at the tip of a cone
    gp_Vec alongU;
};

Foot FootOn(const SurfaceHandle& surface, const gp_Pnt& point);

/// A condition on a small shift: its part along `normal` is `distance`.
struct Limit {
    gp_Vec normal;
    double distance = 0.0;
};

/// The smallest shift that meets all limits, or comes closest to it.
gp_Vec SmallestShift(const std::vector<Limit>& limits);

struct Patch {
    TopoDS_Face face;
    SurfaceHandle old;
    SurfaceHandle now;
    std::optional<gp_Trsf> moved; // For one that keeps its shape. Without a value it changed its size.
    gp_Trsf before;               // Of one that changed its size: how it moved before
    double grown = 0.0;           // Towards the outside
    bool changed = false;
    bool follows = false; // It was not asked to move, but goes along
};

class Mover {
public:
    Mover(const TopoDS_Shape& body, std::span<const FaceMotion> motions);

    TopoDS_Shape Run();

private:
    void FindEnds(const CurveHandle& curve, double first, double last, const std::vector<int>& at, CurveHandle& now,
                  const TopoDS_Vertex& start, const TopoDS_Vertex& end, double& from, double& to);
    [[nodiscard]] Patch& At(int face) { return patches_[static_cast<std::size_t>(face)]; }

    void ReadParts();

    [[nodiscard]] TopoDS_Edge EdgeAt(int i) const { return TopoDS::Edge(edges_.FindKey(i)); }
    [[nodiscard]] const std::vector<int>& FacesAt(int edge) const { return facesOfEdge_[static_cast<std::size_t>(edge - 1)]; }
    [[nodiscard]] bool IsSeam(int edge) const { return FacesAt(edge).size() == 2 && FacesAt(edge)[0] == FacesAt(edge)[1]; }

    /// +1 when the surface points out of the body, or else -1.
    [[nodiscard]] static double SideOf(const Patch& patch) { return patch.face.Orientation() == TopAbs_REVERSED ? -1.0 : 1.0; }

    void Start(const FaceMotion& motion);

    static void Move(Patch& patch, const gp_Trsf& by);

    /// Puts the surface of a face `by` further out.
    static void Grow(Patch& patch, double by);

    [[nodiscard]] bool IsSmooth(int edge) const;

    /// Faces beside the moved ones that must go along: fillets, and the chamfer of a hole that changes size.
    void FollowAlong();

    /// Two faces that touch smoothly, or a face and a place that is given: both go equally far along `normal`.
    struct Tie {
        int a = -1;
        int b = -1; // -1 for a given distance
        gp_Vec normal;
        double distance = 0.0;
    };

    /// One tie at each of three places of an edge, because one alone would not hold a round face.
    void AddTies(std::vector<Tie>& ties, int edge, int neighbor, int a, int b) const;

    /// Of two neighbors, only one moves, and neither is a fillet. It has to slide along the other.
    void CheckTie(int edge, int a, int b) const;

    static std::vector<gp_Vec> SolveTies(const std::vector<Tie>& ties, int count);

    /// The cone at the end of a hole keeps its width when the hole gets wider.
    void TakeChamfer(int face, int from);

    /// How far a neighbor went at an edge, along the direction in which it faces there.
    [[nodiscard]] Limit LimitAt(int edge, int neighbor, double at = 0.5) const;

    void WidenRing(int face, const std::vector<std::pair<int, int>>& neighbors);

    /// The middle of the edge or corner after the faces there have moved, near where they would take it.
    [[nodiscard]] gp_Pnt Guess(const gp_Pnt& at, const std::set<int>& faces) const;

    /// The point on all of these surfaces, coming from `point`. On a seam, it stays where the surface starts.
    [[nodiscard]] std::optional<gp_Pnt> Settle(gp_Pnt point, const std::set<int>& faces, int seamOf = -1,
                                               const std::vector<CurveHandle>& lines = {}) const;

    void PlaceCorners();

    /// The line on a surface that a straight line in its flat image stands for.
    static CurveHandle OnSurface(const SurfaceHandle& surface, FlatCurveHandle flat);

    [[nodiscard]] CurveHandle NewCurve(int index, const CurveHandle& old, double first, double last) const;

    TopoDS_Edge NewEdge(int index);

    [[nodiscard]] bool SamePlace(const TopoDS_Vertex& corner) const {
        return corner.IsNull() || BRep_Tool::Pnt(corner).Distance(points_[static_cast<std::size_t>(corners_.FindIndex(corner) - 1)]) < 1.0e-12;
    }

    /// The flat image of the edge on a face.
    void PutOn(TopoDS_Edge& edge, const TopoDS_Edge& old, const Patch& patch, const CurveHandle& curve, double from, double to, double tolerance,
               bool seam) const;

    /// The same solid, shell, face or outline with the new edges.
    TopoDS_Shape Copied(const TopoDS_Shape& old);

    /// No face may run into one that was not beside it before.
    void CheckCollisions(const TopoDS_Shape& out);

    TopoDS_Shape body_;
    ShapeMap faces_;
    ShapeMap edges_;
    ShapeMap corners_;
    std::vector<Patch> patches_;
    std::vector<std::vector<int>> facesOfEdge_;
    std::vector<std::set<int>> facesOfCorner_;
    std::map<int, CurveHandle> contacts_; // Where fillets begin
    BRep_Builder builder_;
    std::vector<TopoDS_Vertex> newCorners_;
    std::vector<gp_Pnt> points_;
    std::vector<TopoDS_Edge> newEdges_;
    std::map<int, TopoDS_Shape> copies_;
};

} // namespace spark3d::kernel::face_moves
