#pragma once

#include "spark3d/kernel/mesh_shape.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace spark3d::meshedit {

using kernel::Plane3;
using kernel::Result;
using kernel::Triangles;
using kernel::Vec2;
using kernel::Vec3;

/// No change makes a mesh with more triangles than this.
inline constexpr std::size_t kMaxTriangles = 4'000'000;

/// True when this build can join, cut, hollow and rebuild closed meshes. Phones and tablets cannot.
[[nodiscard]] bool HasMeshBooleans();

/// What is wrong with a mesh.
struct MeshCheck {
    int openings = 0;    // Holes and outer rims
    int badEdges = 0;    // Edges with more than two triangles
    int turnedEdges = 0; // Edges whose two triangles face opposite ways
    int pieces = 0;
    [[nodiscard]] bool Closed() const { return pieces > 0 && openings == 0 && badEdges == 0 && turnedEdges == 0; }
};
[[nodiscard]] MeshCheck CheckMesh(const Triangles& mesh);

/// Joins two closed meshes, takes `b` out of `a`, or keeps what they share. The triangles away from
/// the crossing stay as they are.
[[nodiscard]] Result<Triangles> CombineMeshes(const Triangles& a, const Triangles& b, kernel::BooleanOp op);

/// Cuts off the side of the plane that its normal points to. `close` covers the cut, which needs a
/// closed mesh.
[[nodiscard]] Result<Triangles> CutMesh(const Triangles& mesh, const Plane3& plane, bool close);

enum class ShellSide { Inside, Outside };
/// Hollows a closed mesh. The wall grows inwards or outwards from the surface, which stays exact.
/// The other side of the wall follows it with triangles of about the size `detail`; 0 picks one.
[[nodiscard]] Result<Triangles> ShellMesh(const Triangles& mesh, double thickness, ShellSide side, double detail = 0.0);

/// Evens out bumps without shrinking the mesh. `passes` is how often, from 1 to 200. With `keepEdges`,
/// sharp edges and the rims of openings stay.
[[nodiscard]] Result<Triangles> SmoothMesh(const Triangles& mesh, int passes, bool keepEdges);

/// Replaces the triangles with even ones whose sides are about `length` long, on the same surface.
[[nodiscard]] Result<Triangles> RemeshMesh(const Triangles& mesh, double length, bool keepEdges);

struct RepairReport {
    int closedOpenings = 0;
    int removedTriangles = 0; // Double ones, ones without area, and those that hang on an edge
    int turnedPieces = 0;     // Pieces with triangles that faced the wrong way
};
/// Removes double triangles, turns all to face outwards and closes the openings.
[[nodiscard]] Result<Triangles> RepairMesh(const Triangles& mesh, RepairReport* report = nullptr);

/// Makes a new closed mesh around the old one, whatever is wrong with that. Its triangles have sides of
/// about `detail`; 0 picks a length. Sharp edges become a little rounder.
[[nodiscard]] Result<Triangles> RebuildMesh(const Triangles& mesh, double detail = 0.0);

/// Removes the triangles around each point, up to `radius` along the surface, and fills the opening with
/// a smooth patch. A radius of 0 only closes the opening nearest to each point.
[[nodiscard]] Result<Triangles> EraseAndFill(const Triangles& mesh, const std::vector<Vec3>& points, double radius);

/// Joins the openings that are nearest to two points with a band of triangles.
[[nodiscard]] Result<Triangles> BridgeOpenings(const Triangles& mesh, const Vec3& first, const Vec3& second);

/// Heights from a picture, row by row from the top, 0 for low and 255 for high.
struct HeightMap {
    int width = 0;
    int height = 0;
    std::string levels;
    [[nodiscard]] bool IsValid() const {
        return width > 0 && height > 0 && levels.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    }
};
enum class TexturePattern { Picture, Bumps, Hexagons, Knurl, Ribs, Waves };
/// A raised or, with a negative depth, sunk texture around a place on a mesh. It follows the surface and
/// ends at sharp edges.
struct Texture {
    TexturePattern pattern = TexturePattern::Bumps;
    HeightMap picture{}; // Only of Picture, which lies once on the surface
    Vec3 place{};        // The middle
    double width = 20.0;
    double height = 20.0; // A picture keeps its own proportions
    double angleDeg = 0.0;
    double depth = 0.5;
    double spacing = 3.0;  // Of the pattern
    double size = 0.8;     // How much of the spacing a bump or hexagon takes, at the left end
    double endSize = 0.8;  // The same at the right end
    double detail = 0.0;   // Sides of the triangles there; 0 fits the pattern
};
[[nodiscard]] Result<Triangles> AddTexture(const Triangles& mesh, const Texture& texture);

/// A net of mostly four-sided faces, for a freeform body.
struct QuadNet {
    std::vector<Vec3> points; // On the mesh
    std::vector<std::vector<int>> faces;
    std::vector<std::array<int, 2>> sharp; // Edges along the sharp edges of the mesh. The smaller index first
};
/// Lays a net of about `faces` faces over a mesh. It follows the sharp edges when `keepEdges`, and has the
/// same openings as the mesh.
[[nodiscard]] Result<QuadNet> QuadsOver(const Triangles& mesh, int faces, bool keepEdges);

/// A line of a section: its points in the plane. The first point of a closed one is not repeated.
struct SectionLine {
    std::vector<Vec2> points;
    bool closed = false;
};
/// Where the plane crosses the mesh.
[[nodiscard]] std::vector<SectionLine> SectionOf(const Triangles& mesh, const Plane3& plane);

/// A straight line, or an arc or circle that runs counter-clockwise from `start` to `end`.
struct FittedCurve {
    enum class Kind { Line, Arc, Circle };
    Kind kind = Kind::Line;
    Vec2 start{};
    Vec2 end{};
    Vec2 center{};
    double radius = 0.0;
};
/// Lines and arcs that stay within `tolerance` of the points and meet at their ends.
[[nodiscard]] std::vector<FittedCurve> FitCurves(const SectionLine& line, double tolerance);

} // namespace spark3d::meshedit
