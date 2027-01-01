#pragma once

#include "mesh_round.hpp"

#include <BRep_Builder.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

// Private to core/kernel: a solid with exact round faces from the regions of a mesh.
namespace spark3d::kernel::round_solid {

using Kind = RoundSurface::Kind;

inline constexpr double kTurn = 2.0 * std::numbers::pi;

/// The value that is a whole number of turns away and closest to `near`
inline double Unwrapped(double value, double near) {
    return value + kTurn * std::round((near - value) / kTurn);
}

/// A piece of an outline between two corners of the solid.
struct Piece {
    TopoDS_Edge edge;
    double first = 0.0;
    double last = 0.0;
    TopoDS_Vertex from;
    TopoDS_Vertex to;
};

/// The outline that two regions share, from one place where a third region begins to the next.
struct SharedRun {
    std::array<Index, 2> regions{kNone, kNone}; // On the left, and on the right
    std::vector<Index> halves;                  // As they run around the region on the left
    bool closed = false;                        // Comes back to its start without meeting a third region
    Handle(Geom_Curve) curve;
    double first = 0.0;
    double last = 0.0;
    double deviation = 0.0;
    bool plain = false;         // Straight from one corner of the mesh to the next
    std::vector<double> breaks; // Where it needs a corner for the seam of a round face
    std::vector<Piece> pieces;
};

struct Step {
    std::size_t run = 0;
    bool forward = true;
};

using Loop = std::vector<Step>;

struct OrientedPiece {
    const Piece* piece = nullptr;
    bool forward = true;

    [[nodiscard]] const TopoDS_Vertex& Start() const { return forward ? piece->from : piece->to; }
};

/// How a round face is cut open so that it can be laid out flat.
struct Layout {
    RoundSurface surface;
    std::vector<Loop> loops; // As they run around the outside of the surface
    bool full = false;       // The whole surface of a ball or a ring
    bool hasSeam = false;
    int around = 0; // 0 when the seam follows v at one place of u, else 1
    double seam = 0.0;
    /// The two ends of the seam: a loop around, or a pole
    struct End {
        std::optional<std::size_t> loop;
        double pole = 0.0;
        std::size_t run = 0; // Where the seam meets the loop: a break of this run, or else a corner
        std::optional<double> at;
        Index corner = kNone;
    };
    std::array<End, 2> ends;
};

class RoundBuilder {
public:
    RoundBuilder(const ClosedMesh& mesh, const MixedRegions& regions, const std::vector<int>& owners, const RoundAccuracy& accuracy)
        : mesh_(mesh), regions_(regions), owners_(owners), accuracy_(accuracy), tolerance_(accuracy.tolerance), points_(mesh.points), flatCount_(regions.flats.size()), bad_(regions.flats.size() + regions.rounds.size(), 0), vertices_(mesh.points.size()) {}

    RoundSolid Run();

private:
    friend class LoopArranging; // Lays the loops of a round face flat
    [[nodiscard]] bool IsRound(Index region) const { return region >= flatCount_; }
    [[nodiscard]] const RoundSurface& SurfaceOf(Index region) const { return regions_.rounds[region - flatCount_].surface; }
    /// Whether the outline between two regions follows the sides of the triangles. Beside a facet it always
    /// does, because a facet can be too narrow for a curve.
    [[nodiscard]] bool IsPlain(const std::array<Index, 2>& regions) const;
    [[nodiscard]] bool IsAnyBad() const {
        return std::any_of(bad_.begin(), bad_.end(), [](char b) { return b != 0; });
    }

    void MarkBad(const SharedRun& run);

    [[nodiscard]] bool OnOutline(Index half) const {
        return regions_.regionOf[half / 3] != regions_.regionOf[mesh_.twins[half] / 3];
    }

    /// The half-edge that follows on the outline of the same region
    [[nodiscard]] Index Following(Index half) const;

    [[nodiscard]] double DistanceTo(Index region, const gp_Pnt& p) const;

    [[nodiscard]] gp_Pnt NearestOn(Index region, const gp_Pnt& p) const;

    /// Moves a point to where both surfaces meet. Leaves it where it is when that is not close by.
    [[nodiscard]] gp_Pnt OnBoth(const SharedRun& run, const gp_Pnt& start, double reach) const;

    /// The corners of a mesh are a little off the exact surfaces, so exact edges would cross just before
    /// they reach one. This moves them to where all their surfaces meet.
    void PlaceCorners();

    [[nodiscard]] double FarthestFrom(const std::vector<Index>& regions, const gp_Pnt& p) const;

    [[nodiscard]] gp_Pnt MeetingPoint(const std::vector<Index>& regions, const gp_Pnt& start) const;

    void FindRuns();

    [[nodiscard]] std::vector<gp_Pnt> PointsOf(const SharedRun& run) const;

    [[nodiscard]] bool IsStraight(const SharedRun& run) const;

    /// How far the curve leaves the two surfaces
    [[nodiscard]] double DeviationOf(const SharedRun& run, const Handle(Geom_Curve) & curve, double first, double last) const;

    /// The circle on which all points lie, and the angle of the last one. The first one is at 0.
    [[nodiscard]] std::optional<std::pair<Handle(Geom_Curve), double>> CircleThrough(const std::vector<gp_Pnt>& points, bool closed) const;

    bool MakeCurve(SharedRun& run) const;

    void FindLoops();

    static void Reverse(Loop& loop);

    /// The corners of the mesh along a loop. The first one is repeated at the end.
    [[nodiscard]] std::vector<Index> CornersOf(const Loop& loop) const;

    std::optional<Layout> Plan(std::size_t round);

    /// Which poles of a ball, or whether the tip of a cone, lie in a region. Nothing when an outline
    /// comes too close to one.
    [[nodiscard]] std::optional<std::vector<double>> PolesIn(const Layout& layout, Index region) const;

    bool Arrange(Layout& layout, Index region);

    /// How much longer the outline is than its way around where it meets the seam. Very large where the seam
    /// comes too close to a loop that it does not have to meet.
    [[nodiscard]] double SteepnessAt(const std::vector<Index>& corners, const std::vector<double>& at, bool meets, std::size_t k, double seam,
                                     const RoundSurface& surface) const;

    /// Finds where the seam ends on a loop.
    bool MeetLoop(const Layout& layout, Layout::End& end) const;

    TopoDS_Vertex VertexAt(const gp_Pnt& p, double tolerance) const;

    const TopoDS_Vertex& CornerVertex(Index p);

    /// Makes the edges of a run.
    void Cut(SharedRun& run);

    [[nodiscard]] std::vector<OrientedPiece> PiecesOf(const Loop& loop) const;

    TopoDS_Face FlatFace(std::size_t index);

    /// Lays an edge out flat on a surface. Returns where it ends.
    std::pair<double, double> LayOut(const Piece& piece, bool forward, std::pair<double, double> start, const Layout& layout,
                                     const Handle(Geom_Surface) & surface, std::vector<gp_Pnt2d>& outline);

    /// The same with a number of places along the edge. False when these are too few.
    bool LayOutWith(int count, bool isLast, const Piece& piece, bool forward, std::pair<double, double>& start, const Layout& layout,
                    const Handle(Geom_Surface) & surface, std::vector<gp_Pnt2d>& outline);

    TopoDS_Face RoundFace(std::size_t index, const Layout& layout);

    void AddWire(TopoDS_Face& face, const std::vector<OrientedPiece>& pieces) const;

    /// The outline of a loop on the flat layout, without changing anything
    [[nodiscard]] std::vector<gp_Pnt2d> OutlineOf(const Layout& layout, const std::vector<OrientedPiece>& pieces) const;

    bool AddOuter(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface) & surface, std::vector<char>& done,
                  std::array<double, 2>& low, std::array<double, 2>& high);

    void AddHole(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface) & surface, const Loop& loop,
                 const std::array<double, 2>& low, const std::array<double, 2>& high);

    /// The outer outline of a face that goes all the way around: along one end, over the seam, back
    /// along the other end, and over the seam again.
    void AddSeamed(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface) & surface);

    [[nodiscard]] TopoDS_Shape Assemble(const std::vector<TopoDS_Face>& faces) const;

    /// A round face that was laid out wrong covers the rest of its surface instead.
    void CheckAreas(const std::vector<TopoDS_Face>& faces);

    const ClosedMesh& mesh_;
    const MixedRegions& regions_;
    const std::vector<int>& owners_;
    RoundAccuracy accuracy_;
    double tolerance_;
    std::vector<gp_Pnt> points_; // The corners of the mesh, moved to where their surfaces meet
    std::size_t flatCount_;
    std::vector<char> bad_;
    std::vector<TopoDS_Vertex> vertices_;
    std::vector<SharedRun> runs_;
    std::vector<Step> runOf_; // Of each half-edge on an outline
    std::vector<std::vector<Loop>> loopsOf_;
    BRep_Builder builder_;
};

} // namespace spark3d::kernel::round_solid
