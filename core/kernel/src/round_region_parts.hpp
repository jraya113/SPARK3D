#pragma once

#include "mesh_round.hpp"

#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

// Private to core/kernel: finds the round faces in a mesh.
namespace spark3d::kernel::round_regions {

using Kind = RoundSurface::Kind;

inline constexpr double kDegree = std::numbers::pi / 180.0;

/// Facets that turn more than twice this from one to the next were meant to be flat, as on a hexagon.
inline constexpr double kMostTilt = 15.5 * kDegree;

inline constexpr double kMostTiltBothWays = 22.0 * kDegree;

struct Facet {
    std::vector<Index> points;
    std::vector<Index> neighbours;
    std::vector<Index> triangles;
    gp_Pnt middle;
    gp_Vec normal; // Of length 1, or 0 when the facet has no width
    double area = 0.0;
};

inline double Angle(const gp_Vec& a, const gp_Vec& b) {
    return std::atan2(a.Crossed(b).Magnitude(), a.Dot(b));
}

/// Coordinates of a point along the axis and away from it.
std::pair<double, double> AlongAndAway(const gp_Ax3& place, const gp_Pnt& p);

/// Directions around a new axis only depend on the axis, so that parts with one axis match.
gp_Ax3 PlaceAround(const gp_Pnt& origin, const gp_Vec& axis);

class Finder {
public:
    Finder(const ClosedMesh& mesh, std::vector<FlatRegion>& flats, std::vector<Index>& flatOf);

    std::vector<RoundRegion> Run();

private:
    /// A triangle of one round part can lie in the plane of a facet of the next one by chance. Such a
    /// facet is taken apart, and each triangle goes to its own part.
    void TakeMixedFacets(std::vector<RoundRegion>& regions);

    /// Where a round part ends at a slanted cut, its triangles lean more than the others. A face that was
    /// drawn flat is hardly ever a triangle with all corners on the surface next to it.
    void AdoptTriangles(std::vector<RoundRegion>& regions) const;

    /// On a scan, a few facets lie on some round surface everywhere. Such a find is a small part of its
    /// surface, and goes on smoothly into facets that nothing explains.
    void DropChanceFinds(std::vector<RoundRegion>& regions) const;

    /// Puts regions that lie on the surface of a larger neighbour into that one.
    std::vector<RoundRegion> Joined(std::vector<RoundRegion> regions) const;

    [[nodiscard]] bool IsThin(Index facet) const { return facets_[facet].normal.SquareMagnitude() < 0.5; }

    [[nodiscard]] static double TiltLimit(Kind kind) {
        return kind == Kind::Cylinder || kind == Kind::Cone ? kMostTilt : kMostTiltBothWays;
    }

    /// Programs make a few narrow triangles at the poles of balls, which lean more.
    [[nodiscard]] double TiltLimitOf(Kind kind, Index facet) const;

    /// Neighbours that could be the next facet of the same round surface
    [[nodiscard]] std::vector<Index> SmoothNeighbours(Index facet) const;

    /// The largest angle between the facet and the surface at its corners, or nothing when the facet
    /// does not lie on the surface.
    [[nodiscard]] std::optional<double> TiltOn(const RoundSurface& surface, double side, const Facet& facet, double limit) const;

    [[nodiscard]] std::optional<double> TiltOn(const RoundSurface& surface, double side, Index facet, double limit) const {
        return TiltOn(surface, side, facets_[facet], limit);
    }

    [[nodiscard]] double SideOf(const RoundSurface& surface, Index facet) const {
        return surface.Nearest(facets_[facet].middle).second.Dot(facets_[facet].normal) < 0.0 ? -1.0 : 1.0;
    }

    /// True for facets that can be a flat face which was cut off the round part. Its corners lie on
    /// two lines along a shaft, or there are many of them.
    [[nodiscard]] bool CouldBeFlat(const RoundSurface& surface, Index facet) const;

    /// All facets around the seed that lie on the surface
    std::vector<Index> Grow(const RoundSurface& surface, double side, Index seed, double limitOfFlats, std::vector<double>* tilts = nullptr);

    [[nodiscard]] std::vector<Index> PointsOf(const std::vector<Index>& facets) const;

    std::optional<RoundRegion> BestAt(Index seed, bool bothWays);

    void GuessCylinder(Index a, Index b, std::vector<RoundSurface>& out) const;

    void GuessSphere(Index a, Index b, std::vector<RoundSurface>& out) const;

    void GuessCone(Index a, Index b, Index c, std::vector<RoundSurface>& out) const;

    void GuessFromPatch(Index seed, bool torus, std::vector<RoundSurface>& out);

    /// The same as GuessCone, for many facets that are not lined up with the axis
    void GuessConeOver(Index seed, const std::vector<Index>& patch, std::vector<RoundSurface>& out) const;

    void GuessTorus(Index seed, const std::vector<Index>& patch, std::vector<RoundSurface>& out) const;

    [[nodiscard]] static RoundSurface Changed(const RoundSurface& s, const std::array<double, 7>& by);

    /// Least squares over all corners. False when the surface runs away.
    bool Refine(RoundSurface& surface, const std::vector<Index>& points, bool fixRadius = false, bool fixSecond = false) const;

    /// Fits the surface to its facets, and gives a cone a place where its radius is a good reference.
    bool Improve(RoundSurface& surface, const std::vector<Index>& region) const;

    /// Different values, sorted. Values closer than `gap` are one.
    static std::vector<double> Distinct(std::vector<double> values, double gap);

    /// The angle from the first place to the last, without the largest gap around
    static double SpanOf(const std::vector<double>& places);

    /// Few facets can lie on a round surface by chance. Real ones turn in even steps.
    [[nodiscard]] static bool IsEven(const std::vector<double>& places);

    [[nodiscard]] bool IsConvincing(const RoundSurface& surface, const std::vector<Index>& region) const;

    /// Rounds the sizes and directions to even values, as they were most likely drawn.
    void MakeEven(RoundSurface& surface, const std::vector<Index>& points) const;

    const ClosedMesh& mesh_;
    std::vector<FlatRegion>& flats_;
    std::vector<Index>& flatOf_;
    double tolerance_;
    std::vector<Facet> facets_;
    std::vector<char> taken_;
    std::vector<int> seen_;
    int stamp_ = 0;
};

} // namespace spark3d::kernel::round_regions
