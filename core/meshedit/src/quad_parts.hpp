#pragma once

#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"
#include "topology.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

// Private to core/meshedit: quads over a mesh of triangles.
namespace spark3d::meshedit::quad_mesh {

using Index = std::uint32_t;

enum class Place : unsigned char { Free,
                                   OnEdge,
                                   Fixed };

/// The points of the mesh, or of a coarser version of it, and what the fields need there.
struct Level {
    std::vector<Vec3> at, normal;
    std::vector<double> area;
    std::vector<Place> place;
    std::vector<Vec3> along; // The direction of the edge, of points on one
    std::vector<std::vector<std::pair<Index, double>>> next;
    std::vector<Index> up; // The point of the coarser level that stands for each one
    std::vector<Vec3> across; // The first direction of the faces
    std::vector<Vec3> corner; // A corner of the faces near the point
};

/// Turns two crosses, given by one arm each, to fit each other best.
std::pair<Vec3, Vec3> Match(const Vec3& a, const Vec3& normalA, const Vec3& b, const Vec3& normalB);

/// A corner of the faces around a point, and which one it is.
struct Lattice {
    Vec3 at;
    int column = 0, row = 0;
};

struct Pair {
    Lattice a, b;
    double apart = std::numeric_limits<double>::max(); // Squared
};

/// The corners near two points that fit each other best.
Pair Closest(const Level& level, Index i, const Vec3& cornerI, const Vec3& acrossI, Index j, const Vec3& acrossJ, double length);

/// Triangles that are pressed together until one point is left for each corner of the net.
class Press {
public:
    Press(const Triangles& mesh, const std::vector<std::uint64_t>& edges, const Level& fields, double length);

    /// Joins the points that share a corner of the net, and after that all that are still too close.
    void Run(const Level& fields);

    [[nodiscard]] QuadNet Take(const DistanceField& surface);

private:
    static constexpr Index kNone = std::numeric_limits<Index>::max();

    /// 0 for a square, and 1 when a corner is straight or worse.
    static double Bend(const std::array<Vec3, 4>& p);

    void Beside(Index a, Index b, std::vector<Index>& out) const;

    [[nodiscard]] Index Third(Index t, Index a, Index b) const;

    void Neighbors(Index p, std::vector<Index>& out) const;

    void Forget(Index point, Index triangle);

    [[nodiscard]] std::vector<std::pair<double, std::uint64_t>> Sides() const;

    /// Makes one point of two, unless that would change what the surface is. Returns the one that is gone.
    Index Join(Index a, Index b);

    bool JoinShort();

    /// Turns the long side of triangles that are nearly a line, or that face the wrong way.
    bool TurnFlat();

    /// Makes one face of two that share two sides.
    static void DropDoubles(QuadNet& net, std::vector<Place>& place);

    /// Spreads the points evenly over the surface.
    static void Even(QuadNet& net, const std::vector<Place>& place, const DistanceField& surface);

    double length_;
    std::vector<Vec3> points_;
    std::vector<double> weight_;
    std::vector<Place> place_;
    std::vector<Vec3> normal_;
    std::vector<std::array<Index, 3>> corners_;
    std::vector<bool> alive_;
    std::vector<std::vector<Index>> around_;
    std::unordered_set<std::uint64_t> kept_;
    std::vector<Index> beside_, nearA_, nearB_, both_;
};

} // namespace spark3d::meshedit::quad_mesh
