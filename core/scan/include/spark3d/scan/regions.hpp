#pragma once

#include "spark3d/kernel/mesh_shape.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

/// Works on the mesh of a 3D scanner, whose points are never quite where the surface was.
namespace spark3d::scan {

using kernel::Result;
using kernel::Triangles;
using kernel::Vec3;

enum class RegionKind { Free, Plane, Cylinder, Cone, Ball, Ring };

/// The exact shape that fits a part of a scan best.
struct FittedShape {
    RegionKind kind = RegionKind::Free;
    Vec3 origin{};           // On the plane or the axis; the tip of a cone; the middle of a ball or ring
    Vec3 axis{0.0, 0.0, 1.0}; // Length 1. The normal of a plane points out of the material
    double radius = 0.0;     // Of a ring: from its middle to the middle of its tube
    double tubeRadius = 0.0; // Only of a ring
    double halfAngle = 0.0;  // Only of a cone, in radians
    double error = 0.0;      // How far the scan is from it, as the root of the mean square

    /// How far a point is from the shape: above zero outside of a round one, or on the side of the normal.
    [[nodiscard]] double Distance(const Vec3& point) const;
};

struct Region {
    FittedShape shape;
    double area = 0.0;   // In mm^2
    bool hollow = false; // A round one that goes around empty space, such as a hole
};

struct Regions {
    std::vector<Region> regions;
    std::vector<int> of;  // By triangle: which region it belongs to
    double noise = 0.0;   // How far the points of the scan are scattered around the surface
};

struct Sample; // Only used inside
struct ExactOptions; // In exact.hpp
struct ExactSurface;
struct GivenSize;
struct Freeform; // In freeform.hpp
struct FreeformOptions;
struct Neighbor;
struct Covering; // In cover.hpp

struct FindOptions {
    double error = 0.0;    // How far the scan may be from an exact shape. 0 finds it from the scan
    double smallest = 0.0; // Smaller regions join their neighbors, in mm^2. 0 picks a size
};

/// True when this build can find regions. Phones and tablets cannot.
[[nodiscard]] bool CanFindRegions();

/// Called with how much is done, from 0 to 1. Returns false to stop.
using Progress = std::function<bool(double)>;

/// A scan with what is needed to work on it again and again. The triangles keep their order.
class ScanMesh {
public:
    explicit ScanMesh(const Triangles& mesh);

    [[nodiscard]] const std::vector<Vec3>& Points() const { return points_; }
    [[nodiscard]] const std::vector<std::array<std::uint32_t, 3>>& Corners() const { return corners_; }
    [[nodiscard]] double Noise() const { return scatter_; }
    /// True when a program made the mesh and not a scanner: whole faces are exactly flat.
    [[nodiscard]] bool IsExact() const { return isExact_; }
    /// The error that Find uses when the options leave it open.
    [[nodiscard]] double UsualError() const { return ErrorFor({}); }

    /// Divides the scan into flat, round and free regions.
    [[nodiscard]] Result<Regions> Find(const FindOptions& options, const Progress& progress = {}) const;

    /// Fits every region of `of` anew, for regions that come from a file. Those without triangles are left out.
    /// `kinds` says of which kind a region is; the others get the kind that fits best.
    [[nodiscard]] Regions Fit(std::vector<int> of, const std::vector<std::optional<RegionKind>>& kinds = {}) const;

    /// Makes one region of several and fits a shape to it. It takes the place of the first of them.
    [[nodiscard]] Regions Join(const Regions& regions, const std::vector<int>& which) const;
    /// Looks for smaller regions inside of one. Gives the same regions when there are none.
    [[nodiscard]] Result<Regions> Split(const Regions& regions, int which, const Progress& progress = {}) const;
    /// Gives the triangles around a place to a region, or to a new one at the end when `to` is -1. Only the
    /// surface that is connected with the place inside of `radius` changes, not the back of a thin wall.
    [[nodiscard]] Regions Paint(const Regions& regions, const Vec3& place, double radius, int to) const;
    /// Fits a shape of another kind to a region, or the one that fits best.
    [[nodiscard]] Regions Treat(const Regions& regions, int which, std::optional<RegionKind> as) const;

    /// An exact surface for every region that has a shape, in their order. They are looked at together, because
    /// what is parallel or shares an axis shows only between them.
    [[nodiscard]] std::vector<ExactSurface> Exact(const Regions& regions, const ExactOptions& options,
                                                  const std::vector<GivenSize>& given) const;
    [[nodiscard]] std::vector<ExactSurface> Exact(const Regions& regions, const ExactOptions& options) const;
    /// How far a surface may move when the options leave it open.
    [[nodiscard]] double UsualReach() const;

    /// Divides a part of the scan into pieces that one smooth surface can cover each, because they don't turn over.
    /// Most regions stay whole. The largest piece comes first.
    [[nodiscard]] std::vector<std::vector<int>> FreePieces(const std::vector<int>& triangles) const;
    /// Divides a piece in about two, each of them connected, for when no surface follows all of it.
    [[nodiscard]] std::vector<std::vector<int>> Halves(const std::vector<int>& triangles) const;
    /// The smoothest surface that follows these triangles within the limit.
    [[nodiscard]] Result<Freeform> FitFreeform(const std::vector<int>& triangles, const std::vector<Neighbor>& neighbors,
                                               const FreeformOptions& options, const Progress& progress = {}) const;

    /// Finds surfaces for all triangles that `given` has none for: exact ones for the regions, smooth ones that follow the scan
    /// within the limit, and planes for what is left. 0 as limit takes it from the scan. Triangles too few or too rough stay open.
    [[nodiscard]] Result<Covering> CoverAll(const Regions& regions, Covering given, double within, const Progress& progress = {}) const;

    /// The triangle nearest to a place, or -1 for an empty scan.
    [[nodiscard]] int TriangleAt(const Vec3& place) const;

private:
    friend class FreeformFitting; // Fits one smooth surface to a part of a scan
    friend class RegionSearch; // Finds the shapes in a part of a scan
    friend class CoverMaking; // Covers a whole scan with surfaces
    friend class ExactSearch; // Finds the flat and round faces of a mesh from a CAD program
    friend class Halving; // Divides triangles into two groups that lie together
    /// Joins triangles without a surface to planes that they are not farther from than `most`.
    void CoverFlat(Covering& out, double most) const;
    /// Fits the regions of `changed` anew. The others keep their shape from `before`, which has the same numbers.
    [[nodiscard]] Regions FitSome(const Regions& before, std::vector<int> of, const std::vector<int>& changed,
                                  const std::vector<std::optional<RegionKind>>& kinds) const;
    [[nodiscard]] Region FitOne(const std::vector<Sample>& points, std::optional<RegionKind> kind) const;

    /// The points of the regions with a mark in `wanted`, by region. Those at edges are only used when there are
    /// hardly any others.
    [[nodiscard]] std::vector<std::vector<Sample>> SamplesOf(const std::vector<int>& of, const std::vector<char>& wanted) const;

    struct Point {        // What the surface around a point tells
        Vec3 smooth{};    // Where the point would be without its scatter
        Vec3 normal{};
        double spread = 0.0;
        bool crease = false; // Around it, the surface has an edge
    };
    struct Group { // Room for the points around a point, to use again and again
        std::vector<std::uint32_t> points;
        std::vector<std::uint32_t> seen; // By point: the last round that met it
        std::uint32_t round = 0;
    };
    [[nodiscard]] std::vector<int> FindIn(const std::vector<char>& inside, const FindOptions& options, double error,
                                          std::vector<FittedShape>& shapes, const Progress& progress) const;
    /// Gives small pieces to a large neighbor whose shape explains them too.
    void JoinCrumbs(std::vector<int>& of, const std::vector<FittedShape>& shapes, double error) const;
    [[nodiscard]] double ErrorFor(const FindOptions& options) const;
    [[nodiscard]] bool Bowl(std::size_t i, std::size_t count, Point& here, Group& around) const;
    void Examine();
    /// The same for the mesh of a program, whose corners are exact, but far apart on its flat faces.
    void ExamineExact();
    [[nodiscard]] bool LooksExact() const;
    /// Finds the faces that the program divided, and searches only what is left.
    [[nodiscard]] std::vector<int> FindExact(const FindOptions& options, std::vector<FittedShape>& shapes, const Progress& progress) const;
    /// Joins neighboring faces that lie in one plane, apart from errors that are too large for a solid.
    void JoinFlat(kernel::MeshFaces& faces, double error) const;
    [[nodiscard]] Vec3 NormalOf(std::size_t triangle) const;
    /// The way up from which these triangles can be seen best, and how much of their area turns too far away from it.
    [[nodiscard]] std::pair<Vec3, double> ViewOf(const std::vector<int>& triangles) const;
    /// Whether two triangles of an exact mesh meet at an edge.
    [[nodiscard]] bool IsSharp(std::size_t t, std::size_t n) const;
    /// Divided along the edges.
    [[nodiscard]] std::vector<std::vector<int>> SmoothParts(const std::vector<int>& triangles) const;
    [[nodiscard]] bool IsOnePiece(const std::vector<int>& triangles) const;

    std::vector<Vec3> points_;
    std::vector<std::array<std::uint32_t, 3>> corners_;
    std::vector<double> areas_;                         // By triangle
    std::vector<std::array<int, 3>> beside_;            // By triangle: the one across each side, or -1
    std::vector<std::size_t> firstNext_;                // Into `next_`, by point
    std::vector<std::uint32_t> next_;                   // The points around each point
    std::vector<Point> around_;
    double noise_ = 0.0;   // Between neighbors
    double scatter_ = 0.0; // Over a wider place
    double spacing_ = 0.0; // The usual length of a side
    double area_ = 0.0;
    double size_ = 0.0;
    bool isExact_ = false;
};

} // namespace spark3d::scan
