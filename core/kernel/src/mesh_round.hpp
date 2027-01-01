#pragma once

#include "spark3d/kernel/free_surface.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <Geom_Surface.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::kernel {

// Private to core/kernel: what the files that turn meshes into solids share.

using Index = std::uint32_t;
inline constexpr Index kNone = std::numeric_limits<Index>::max();

/// Triangles whose neighbours are known. Side `s` of a triangle goes from corner s to corner s + 1,
/// and half-edge 3 * t + s is side s of triangle t.
struct ClosedMesh {
    std::vector<gp_Pnt> points;
    std::vector<std::array<Index, 3>> corners;
    std::vector<Index> twins; // The half-edge on the other side of each half-edge
    std::vector<int> parts;   // The connected part that each triangle belongs to
    int partCount = 0;
    double tolerance = 0.0; // Distances below this are rounding errors of the file

    /// How far a corner may lie beside the plane or the straight line that it belongs to. Its own
    /// rounding errors and those of the plane or line add up.
    [[nodiscard]] double Flatness() const { return 2.0 * tolerance; }
    [[nodiscard]] Index From(Index half) const { return corners[half / 3][half % 3]; }
    [[nodiscard]] Index To(Index half) const { return corners[half / 3][(half + 1) % 3]; }
    [[nodiscard]] static Index Next(Index half) { return half - half % 3 + (half + 1) % 3; }

    [[nodiscard]] gp_Vec AreaVector(Index triangle) const {
        const auto& [a, b, c] = corners[triangle];
        return gp_Vec(points[a], points[b]).Crossed(gp_Vec(points[a], points[c])) * 0.5;
    }
};

/// Neighbouring triangles that lie in one plane.
struct FlatRegion {
    gp_Pnt origin;
    gp_Vec normal;
    int part = 0;
};

/// A round surface around the main direction of `place`. Its own normal points away from the axis,
/// or away from the middle of a ball or tube. A plane and a height surface look along that direction.
struct RoundSurface {
    enum class Kind { Cylinder, Cone, Sphere, Torus, Plane, Heights };
    Kind kind = Kind::Cylinder;
    gp_Ax3 place;
    double radius = 0.0; // Of a cone, at the origin of `place`. Of a torus, to the middle of the tube
    double second = 0.0; // The half angle of a cone, or the radius of the tube of a torus
    std::shared_ptr<const HeightSurface> heights{}; // Only of a height surface

    /// Whether a coordinate, 0 or 1, comes back to its start after a full turn.
    [[nodiscard]] bool Turns(std::size_t coordinate) const {
        return coordinate == 0 ? kind != Kind::Plane && kind != Kind::Heights : kind == Kind::Torus;
    }

    /// The nearest place on the surface, and the direction that the surface faces there.
    [[nodiscard]] std::pair<gp_Pnt, gp_Vec> Nearest(const gp_Pnt& p) const;
    /// Positive outside
    [[nodiscard]] double Distance(const gp_Pnt& p) const;
    /// The two coordinates of the nearest place, both from the main direction of X on.
    [[nodiscard]] std::pair<double, double> Coordinates(const gp_Pnt& p) const;
    [[nodiscard]] Handle(Geom_Surface) Make() const;
};

/// A round part of a mesh.
struct RoundRegion {
    RoundSurface surface;
    bool inward = false;       // The mesh faces against the normal of the surface, as in a hole.
    std::vector<Index> facets; // The flat regions that it takes the place of
    bool plain = false;        // Its outline follows the sides of the triangles
};

/// About how many groups of triangles that face the same way a mesh has, also when it is not closed
[[nodiscard]] std::size_t CountFlatGroups(const Triangles& mesh);

/// How far the corners of a round part may lie from its exact surface.
[[nodiscard]] double RoundTolerance(const ClosedMesh& mesh);

/// Finds cylinders, cones, balls and tubes that a program once cut into flat facets. The corners of
/// the facets have to lie on the surface. Splits a flat region that belongs to several round ones.
[[nodiscard]] std::vector<RoundRegion> FindRoundRegions(const ClosedMesh& mesh, std::vector<FlatRegion>& flats, std::vector<Index>& flatOf);

/// Regions for building faces: the flat ones, then the round ones.
struct MixedRegions {
    std::vector<FlatRegion> flats;
    std::vector<RoundRegion> rounds;
    std::vector<Index> regionOf; // Of each triangle. The round ones count on from the flat ones.
};

/// How well the faces have to follow the mesh.
struct RoundAccuracy {
    double tolerance = 0.0;                  // How far the corners may lie from the surfaces
    double leastArea = 0.97, mostArea = 1.35; // Of a face, as a share of its triangles
    bool straightFacets = false;             // Flat regions keep straight sides where they meet round ones
};

/// Builds a solid from every part, with exact round faces. `owners` says which part each hollow space
/// belongs to. When it fails, the shape is null and `bad` marks the round regions that did not work,
/// or all of them.
struct RoundSolid {
    TopoDS_Shape shape;
    std::vector<char> bad;
    std::vector<TopoDS_Face> faces{}; // By region
};
[[nodiscard]] RoundSolid BuildRoundSolid(const ClosedMesh& mesh, const MixedRegions& regions, const std::vector<int>& owners,
                                         const RoundAccuracy& accuracy);

// What mesh_shape.cpp shares

[[nodiscard]] bool HasValidCorners(const Triangles& mesh);
/// The size of the rounding errors in a file with these points
[[nodiscard]] double RoundingOf(const std::vector<Vec3>& points);
/// Joins points up to `tolerance` apart. Returns the new number of each.
[[nodiscard]] std::vector<Index> JoinPoints(const std::vector<Vec3>& in, double tolerance, std::vector<gp_Pnt>& out);
/// Joins corners up to `tolerance` apart, and makes the triangles of `mesh` neighbours. Closes gaps only
/// when `closed` is given. Returns why the mesh cannot be a solid, or nothing.
[[nodiscard]] std::string JoinIntoClosedMesh(const Triangles& in, double tolerance, ClosedGaps* closed, ClosedMesh& mesh);
/// Turns every part so that it faces outside, and hollow spaces inside. Returns which part each hollow one belongs to, or -1.
[[nodiscard]] std::vector<int> FindCavities(ClosedMesh& mesh);
[[nodiscard]] std::vector<FlatRegion> FindFlatRegions(const ClosedMesh& mesh, std::vector<Index>& regionOf);
/// Makes a region of each triangle in the `bad` regions. False when there was nothing to take apart.
bool TakeApart(const ClosedMesh& mesh, const std::vector<char>& bad, std::vector<FlatRegion>& regions, std::vector<Index>& regionOf);

} // namespace spark3d::kernel
