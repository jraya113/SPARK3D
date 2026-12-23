#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::freeform {

/// Two points of a cage, the smaller index first.
using CageEdge = std::array<int, 2>;

[[nodiscard]] constexpr CageEdge EdgeOf(int a, int b) { return a < b ? CageEdge{a, b} : CageEdge{b, a}; }

/// The points that pull a freeform body into shape. The body is the smooth surface of Catmull and
/// Clark that belongs to this net, so it lies a little inside of it.
struct Cage {
    std::vector<kernel::Vec3> points;
    std::vector<std::vector<int>> faces; // Points of each face, counterclockwise from outside
    std::vector<CageEdge> creases;       // Edges where the surface has a sharp edge. Sorted
    std::vector<int> frozen{};           // Points that no change may move. Sorted
    /// Both sides of this plane stay alike: every change happens on the other side too.
    std::optional<kernel::Plane3> symmetry{};

    friend bool operator==(const Cage& a, const Cage& b) {
        const auto same = [](const kernel::Vec3& p, const kernel::Vec3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
        return a.faces == b.faces && a.creases == b.creases && a.frozen == b.frozen &&
               a.symmetry.has_value() == b.symmetry.has_value() &&
               (!a.symmetry || (same(a.symmetry->origin, b.symmetry->origin) && same(a.symmetry->normal, b.symmetry->normal))) &&
               std::equal(a.points.begin(), a.points.end(), b.points.begin(), b.points.end(), same);
    }
};

/// Every edge once, sorted.
[[nodiscard]] std::vector<CageEdge> EdgesOf(const Cage& cage);

/// Why this is no net that a surface can be made from, or an empty text.
[[nodiscard]] std::string CheckCage(const Cage& cage);

/// True when the net has no open border, so that it encloses a solid.
[[nodiscard]] bool IsClosed(const Cage& cage);

/// How many faces a new form has in each direction.
struct Divisions {
    int first = 2;
    int second = 2;
    int third = 2;
};

// The first forms to start from. The body, not its cage, has the given size. They lie in the middle
// of the origin, except that box and cylinder stand on the XY plane.

[[nodiscard]] kernel::Result<Cage> MakeBox(double dx, double dy, double dz, const Divisions& divisions);
/// `divisions` counts around, along the height, and is not used after that. The ends have sharp
/// edges when `sharp`, else they are round.
[[nodiscard]] kernel::Result<Cage> MakeCylinder(double radius, double height, bool sharp, const Divisions& divisions);
[[nodiscard]] kernel::Result<Cage> MakeSphere(double radius);
/// `divisions` counts around the axis and around the tube.
[[nodiscard]] kernel::Result<Cage> MakeTorus(double majorRadius, double minorRadius, const Divisions& divisions);
/// A flat sheet, which has an area but no volume.
[[nodiscard]] kernel::Result<Cage> MakePlane(double dx, double dy, const Divisions& divisions);

/// The smooth surface of a cage.
struct CageShape {
    kernel::Shape shape;     // A solid when the cage is closed, else a sheet
    std::vector<int> faces;  // For each face of the shape, in its order: the face of the cage
    /// For each edge of the shape: where its edge of the cage is in EdgesOf, or -1 for one that lies
    /// inside of a face of the cage.
    std::vector<int> edges;
    std::vector<int> edgeFaces; // For each edge of the shape: a face of the cage that it lies on
};

[[nodiscard]] kernel::Result<CageShape> ShapeOf(const Cage& cage);

/// A cage whose body goes through all `points`, with sharp edges along `sharp`.
[[nodiscard]] kernel::Result<Cage> CageThrough(std::vector<kernel::Vec3> points, std::vector<std::vector<int>> faces, std::vector<CageEdge> sharp);

/// Points on the body: at each point of the cage, and in the middle of each face and edge.
[[nodiscard]] std::vector<kernel::Vec3> PointsOnBody(const Cage& cage);

/// The largest angle, in degrees, between the faces of the body at an edge that should be smooth.
[[nodiscard]] double LargestKink(const Cage& cage);

} // namespace spark3d::freeform
