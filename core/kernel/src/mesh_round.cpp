// Finds the round surfaces that a mesh was made from.
#include "mesh_round.hpp"

#include "height_spline.hpp"

#include <Geom_BSplineSurface.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <gp_Dir.hxx>
#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <numeric>

namespace spark3d::kernel {

namespace {

using Kind = RoundSurface::Kind;

constexpr double kDegree = std::numbers::pi / 180.0;
/// Facets that turn more than twice this from one to the next were meant to be flat, as on a hexagon.
constexpr double kMostTilt = 15.5 * kDegree;
constexpr double kMostTiltBothWays = 22.0 * kDegree;

struct Facet {
    std::vector<Index> points;
    std::vector<Index> neighbours;
    std::vector<Index> triangles;
    gp_Pnt middle;
    gp_Vec normal; // Of length 1, or 0 when the facet has no width
    double area = 0.0;
};

double Angle(const gp_Vec& a, const gp_Vec& b) {
    return std::atan2(a.Crossed(b).Magnitude(), a.Dot(b));
}

/// Coordinates of a point along the axis and away from it.
std::pair<double, double> AlongAndAway(const gp_Ax3& place, const gp_Pnt& p) {
    const gp_Vec from(place.Location(), p);
    const double z = from.Dot(gp_Vec(place.Direction()));
    return {z, (from - gp_Vec(place.Direction()) * z).Magnitude()};
}

/// Directions around a new axis only depend on the axis, so that parts with one axis match.
gp_Ax3 PlaceAround(const gp_Pnt& origin, const gp_Vec& axis) {
    const gp_Dir z(axis);
    const gp_Dir x = std::abs(z.X()) < 0.9 ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0);
    return {origin, z, gp_Dir(gp_Vec(x) - gp_Vec(z) * z.Dot(x))};
}

/// Solves a small system by elimination. False when it has no single answer.
template <std::size_t N>
bool Solve(std::array<std::array<double, N>, N> a, std::array<double, N> b, std::array<double, N>& x) {
    for (std::size_t c = 0; c < N; ++c) {
        std::size_t best = c;
        for (std::size_t r = c + 1; r < N; ++r) {
            best = std::abs(a[r][c]) > std::abs(a[best][c]) ? r : best;
        }
        if (!(std::abs(a[best][c]) > 1.0e-14)) {
            return false;
        }
        std::swap(a[c], a[best]);
        std::swap(b[c], b[best]);
        for (std::size_t r = c + 1; r < N; ++r) {
            const double f = a[r][c] / a[c][c];
            for (std::size_t k = c; k < N; ++k) {
                a[r][k] -= f * a[c][k];
            }
            b[r] -= f * b[c];
        }
    }
    for (std::size_t c = N; c-- > 0;) {
        double sum = b[c];
        for (std::size_t k = c + 1; k < N; ++k) {
            sum -= a[c][k] * x[k];
        }
        x[c] = sum / a[c][c];
    }
    return true;
}

/// The circle that fits flat points best: middle and radius.
std::optional<std::array<double, 3>> FitCircle(const std::vector<std::pair<double, double>>& points) {
    double mx = 0.0;
    double my = 0.0;
    for (const auto& [x, y] : points) {
        mx += x / static_cast<double>(points.size());
        my += y / static_cast<double>(points.size());
    }
    double size = 0.0;
    for (const auto& [x, y] : points) {
        size = std::max(size, std::hypot(x - mx, y - my));
    }
    if (points.size() < 3 || !(size > 0.0)) {
        return std::nullopt;
    }
    std::array<std::array<double, 3>, 3> a{};
    std::array<double, 3> b{};
    for (const auto& [px, py] : points) {
        const std::array<double, 3> row{(px - mx) / size, (py - my) / size, 1.0};
        const double square = row[0] * row[0] + row[1] * row[1];
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                a[i][k] += row[i] * row[k];
            }
            b[i] += row[i] * square;
        }
    }
    std::array<double, 3> x{};
    if (!Solve(a, b, x)) {
        return std::nullopt;
    }
    const double radius = std::sqrt(std::max(0.0, x[2] + 0.25 * (x[0] * x[0] + x[1] * x[1])));
    return std::array<double, 3>{mx + 0.5 * x[0] * size, my + 0.5 * x[1] * size, radius * size};
}

class Finder {
public:
    Finder(const ClosedMesh& mesh, std::vector<FlatRegion>& flats, std::vector<Index>& flatOf)
        : mesh_(mesh), flats_(flats), flatOf_(flatOf), tolerance_(RoundTolerance(mesh)), facets_(flats.size()),
          taken_(flats.size(), 0), seen_(flats.size(), 0) {
        for (Index t = 0; t < mesh.corners.size(); ++t) {
            Facet& facet = facets_[flatOf[t]];
            facet.points.insert(facet.points.end(), mesh.corners[t].begin(), mesh.corners[t].end());
            facet.normal += mesh.AreaVector(t);
            facet.triangles.push_back(t);
            for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                if (mesh.twins[half] != kNone && flatOf[mesh.twins[half] / 3] != flatOf[t]) {
                    facet.neighbours.push_back(flatOf[mesh.twins[half] / 3]);
                }
            }
        }
        const auto tidy = [](std::vector<Index>& list) {
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        };
        for (auto& facet : facets_) {
            tidy(facet.points);
            tidy(facet.neighbours);
            gp_XYZ sum;
            double reach = 0.0;
            for (const Index p : facet.points) {
                sum += mesh.points[p].XYZ() / static_cast<double>(facet.points.size());
                reach = std::max(reach, mesh.points[facet.points.front()].Distance(mesh.points[p]));
            }
            facet.middle = sum;
            facet.area = facet.normal.Magnitude();
            facet.normal = facet.area > 4.0 * mesh.tolerance * reach ? facet.normal / facet.area : gp_Vec();
        }
    }

    std::vector<RoundRegion> Run() {
        std::vector<Index> order(facets_.size());
        std::iota(order.begin(), order.end(), Index{0});
        std::stable_sort(order.begin(), order.end(), [this](Index a, Index b) { return facets_[a].area > facets_[b].area; });
        std::vector<RoundRegion> found;
        constexpr int kMostMisses = 3000; // A scan has no round parts, and would only take time.
        // Each row of facets around a ball or a tube lies on a cone too, and a few facets of a shaft lie on
        // some very large ball. So the large balls and tubes come first, and for the small ones the kind
        // that takes more facets wins.
        constexpr std::size_t kMany = 30;
        enum class Pass { LargeBothWays, OneWay, BothWays };
        for (const Pass pass : {Pass::LargeBothWays, Pass::OneWay, Pass::BothWays}) {
            int misses = 0;
            for (const Index seed : order) {
                if (misses > kMostMisses) {
                    break;
                }
                if (taken_[seed] != 0 || IsThin(seed)) {
                    continue;
                }
                auto region = BestAt(seed, pass != Pass::OneWay);
                if (region && pass == Pass::LargeBothWays && region->facets.size() < kMany) {
                    continue;
                }
                if (region && pass == Pass::OneWay) {
                    if (auto other = BestAt(seed, true); other && other->facets.size() > region->facets.size()) {
                        region = std::move(other);
                    }
                }
                if (region) {
                    for (const Index f : region->facets) {
                        taken_[f] = 1;
                    }
                    found.push_back(std::move(*region));
                } else {
                    ++misses;
                }
            }
        }
        found = Joined(std::move(found));
        TakeMixedFacets(found);
        AdoptTriangles(found);
        found = Joined(std::move(found));
        DropChanceFinds(found);
        return found;
    }

private:
    /// A triangle of one round part can lie in the plane of a facet of the next one by chance. Such a
    /// facet is taken apart, and each triangle goes to its own part.
    void TakeMixedFacets(std::vector<RoundRegion>& regions) {
        std::vector<Index> regionOf(facets_.size(), kNone);
        for (std::size_t r = 0; r < regions.size(); ++r) {
            for (const Index f : regions[r].facets) {
                regionOf[f] = static_cast<Index>(r);
            }
        }
        const std::size_t count = facets_.size();
        for (Index f = 0; f < count; ++f) {
            const Facet facet = facets_[f];
            if (regionOf[f] != kNone || facet.triangles.size() < 2) {
                continue;
            }
            std::vector<Index> places;
            for (const Index t : facet.triangles) {
                Facet single;
                single.points.assign(mesh_.corners[t].begin(), mesh_.corners[t].end());
                single.triangles = {t};
                single.normal = facet.normal;
                const auto fits = [&](Index other) {
                    if (regionOf[other] == kNone) {
                        return false;
                    }
                    const auto& [surface, inward, facets, plain] = regions[regionOf[other]];
                    return TiltOn(surface, inward ? -1.0 : 1.0, single, TiltLimit(surface.kind)).has_value();
                };
                const auto to = std::find_if(facet.neighbours.begin(), facet.neighbours.end(), fits);
                if (to == facet.neighbours.end()) {
                    break;
                }
                places.push_back(regionOf[*to]);
            }
            const bool isMixed = places.size() == facet.triangles.size() &&
                                 std::any_of(places.begin(), places.end(), [&](Index r) { return r != places.front(); });
            for (std::size_t i = 0; isMixed && i < places.size(); ++i) {
                Index part = f;
                if (i > 0) {
                    part = static_cast<Index>(flats_.size());
                    flats_.push_back(flats_[f]);
                    flatOf_[facet.triangles[i]] = part;
                    facets_.emplace_back();
                }
                const auto& corners = mesh_.corners[facet.triangles[i]];
                facets_[part] = facet;
                facets_[part].points.assign(corners.begin(), corners.end());
                facets_[part].triangles = {facet.triangles[i]};
                regions[places[i]].facets.push_back(part);
            }
        }
    }

    /// Where a round part ends at a slanted cut, its triangles lean more than the others. A face that was
    /// drawn flat is hardly ever a triangle with all corners on the surface next to it.
    void AdoptTriangles(std::vector<RoundRegion>& regions) const {
        constexpr std::size_t kEnough = 8; // Too few facets do not say enough about the surface.
        constexpr double kMostTiltOfTriangle = 40.0 * kDegree;
        std::vector<char> free(facets_.size(), 1);
        for (const auto& region : regions) {
            for (const Index f : region.facets) {
                free[f] = 0;
            }
        }
        for (auto& [surface, inward, facets, plain] : regions) {
            for (std::size_t i = 0; facets.size() >= kEnough && i < facets.size(); ++i) { // Grows on the way
                for (const Index other : facets_[facets[i]].neighbours) {
                    if (free[other] != 0 && facets_[other].triangles.size() == 1 &&
                        TiltOn(surface, inward ? -1.0 : 1.0, other, kMostTiltOfTriangle)) {
                        free[other] = 0;
                        facets.push_back(other);
                    }
                }
            }
        }
    }

    /// On a scan, a few facets lie on some round surface everywhere. Such a find is a small part of its
    /// surface, and goes on smoothly into facets that nothing explains.
    void DropChanceFinds(std::vector<RoundRegion>& regions) const {
        std::vector<char> strong(regions.size(), 0);
        std::vector<Index> regionOf(facets_.size(), kNone);
        for (std::size_t r = 0; r < regions.size(); ++r) {
            const RoundSurface& surface = regions[r].surface;
            double area = 0.0;
            std::vector<double> around;
            for (const Index f : regions[r].facets) {
                regionOf[f] = static_cast<Index>(r);
                area += facets_[f].area;
                if (!IsThin(f)) {
                    around.push_back(surface.Coordinates(facets_[f].middle).first);
                }
            }
            const double whole = surface.kind == Kind::Sphere ? 4.0 * std::numbers::pi * surface.radius * surface.radius
                                                              : 4.0 * std::numbers::pi * std::numbers::pi * surface.radius * surface.second;
            const bool oneWay = surface.kind == Kind::Cylinder || surface.kind == Kind::Cone;
            constexpr std::size_t kMany = 50;
            strong[r] = regions[r].facets.size() >= kMany ||
                        (oneWay ? SpanOf(Distinct(around, 0.05 * kDegree)) > 75.0 * kDegree : area > 0.1 * whole)
                            ? 1
                            : 0;
        }
        const auto isSmooth = [this](Index a, Index b) {
            return IsThin(a) || IsThin(b) || Angle(facets_[a].normal, facets_[b].normal) <= 2.0 * kMostTiltBothWays;
        };
        // A flat face beside a rounding meets it smoothly too, but no other loose facets.
        std::vector<char> loose(facets_.size(), 0);
        for (Index f = 0; f < facets_.size(); ++f) {
            const auto isLoose = [&](Index other) {
                return other < regionOf.size() && isSmooth(f, other) && (regionOf[other] == kNone || strong[regionOf[other]] == 0);
            };
            loose[f] = regionOf[f] == kNone && std::count_if(facets_[f].neighbours.begin(), facets_[f].neighbours.end(), isLoose) >= 2 ? 1 : 0;
        }
        for (std::size_t r = 0; r < regions.size(); ++r) {
            std::size_t rim = 0;
            std::size_t vague = 0;
            for (const Index f : regions[r].facets) {
                for (const Index t : facets_[f].triangles) {
                    for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                        const Index other = mesh_.twins[half] == kNone ? f : flatOf_[mesh_.twins[half] / 3];
                        if (regionOf[other] == r) {
                            continue;
                        }
                        ++rim;
                        const bool isVague = regionOf[other] == kNone ? loose[other] != 0 : strong[regionOf[other]] == 0;
                        vague += isVague && isSmooth(f, other) ? 1 : 0;
                    }
                }
            }
            if (strong[r] == 0 && 2 * vague > rim) {
                regions[r].facets.clear();
            }
        }
        std::erase_if(regions, [](const RoundRegion& region) { return region.facets.empty(); });
    }

    /// Puts regions that lie on the surface of a larger neighbour into that one.
    std::vector<RoundRegion> Joined(std::vector<RoundRegion> regions) const {
        std::stable_sort(regions.begin(), regions.end(), [](const auto& a, const auto& b) { return a.facets.size() > b.facets.size(); });
        std::vector<Index> regionOf(facets_.size(), kNone);
        for (std::size_t r = 0; r < regions.size(); ++r) {
            for (const Index f : regions[r].facets) {
                regionOf[f] = static_cast<Index>(r);
            }
        }
        for (std::size_t r = regions.size(); r-- > 1;) {
            std::vector<Index> larger;
            for (const Index f : regions[r].facets) {
                for (const Index t : facets_[f].triangles) {
                    for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                        const Index other = mesh_.twins[half] == kNone ? kNone : regionOf[flatOf_[mesh_.twins[half] / 3]];
                        if (other < r) {
                            larger.push_back(other);
                        }
                    }
                }
            }
            std::sort(larger.begin(), larger.end());
            larger.erase(std::unique(larger.begin(), larger.end()), larger.end());
            for (const Index to : larger) {
                const RoundSurface& surface = regions[to].surface;
                const double side = regions[to].inward ? -1.0 : 1.0;
                const auto fits = [&](Index f) { return TiltOn(surface, side, f, TiltLimitOf(surface.kind, f)).has_value(); };
                if (std::all_of(regions[r].facets.begin(), regions[r].facets.end(), fits)) {
                    for (const Index f : regions[r].facets) {
                        regionOf[f] = to;
                        regions[to].facets.push_back(f);
                    }
                    regions[r].facets.clear();
                    break;
                }
                // Two parts of one surface that were fitted apart
                if (regions[r].surface.kind != surface.kind || regions[r].inward != regions[to].inward) {
                    continue;
                }
                RoundRegion both = regions[to];
                both.facets.insert(both.facets.end(), regions[r].facets.begin(), regions[r].facets.end());
                const auto fitsBoth = [&](Index f) { return TiltOn(both.surface, side, f, TiltLimitOf(both.surface.kind, f)).has_value(); };
                if (Refine(both.surface, PointsOf(both.facets)) && std::all_of(both.facets.begin(), both.facets.end(), fitsBoth)) {
                    MakeEven(both.surface, PointsOf(both.facets));
                    for (const Index f : regions[r].facets) {
                        regionOf[f] = to;
                    }
                    regions[to] = std::move(both);
                    regions[r].facets.clear();
                    break;
                }
            }
        }
        std::erase_if(regions, [](const RoundRegion& region) { return region.facets.empty(); });
        return regions;
    }

    [[nodiscard]] bool IsThin(Index facet) const { return facets_[facet].normal.SquareMagnitude() < 0.5; }

    [[nodiscard]] static double TiltLimit(Kind kind) {
        return kind == Kind::Cylinder || kind == Kind::Cone ? kMostTilt : kMostTiltBothWays;
    }

    /// Programs make a few narrow triangles at the poles of balls, which lean more.
    [[nodiscard]] double TiltLimitOf(Kind kind, Index facet) const {
        const bool bothWays = kind == Kind::Sphere || kind == Kind::Torus;
        return bothWays && facets_[facet].points.size() == 3 ? 1.5 * kMostTiltBothWays : TiltLimit(kind);
    }

    /// Neighbours that could be the next facet of the same round surface
    [[nodiscard]] std::vector<Index> SmoothNeighbours(Index facet) const {
        std::vector<Index> out;
        for (const Index other : facets_[facet].neighbours) {
            if (taken_[other] == 0 && !IsThin(other) && Angle(facets_[facet].normal, facets_[other].normal) <= 2.0 * kMostTiltBothWays) {
                out.push_back(other);
            }
        }
        return out;
    }

    /// The largest angle between the facet and the surface at its corners, or nothing when the facet
    /// does not lie on the surface.
    [[nodiscard]] std::optional<double> TiltOn(const RoundSurface& surface, double side, const Facet& facet, double limit) const {
        const bool isThin = facet.normal.SquareMagnitude() < 0.5;
        double most = 0.0;
        for (const Index p : facet.points) {
            const auto [near, normal] = surface.Nearest(mesh_.points[p]);
            if (!(near.Distance(mesh_.points[p]) <= tolerance_)) {
                return std::nullopt;
            }
            if (!isThin && normal.SquareMagnitude() > 0.5) { // The tip of a cone faces nowhere.
                most = std::max(most, Angle(normal * side, facet.normal));
            }
        }
        // The end of a rounded shaft touches the rounding all around, but its middle is far away.
        const double sinks = std::sin(isThin ? kMostTiltBothWays : most + 0.01);
        const auto isNear = [&](Index t) {
            const auto& [a, b, c] = mesh_.corners[t];
            const gp_Pnt middle((mesh_.points[a].XYZ() + mesh_.points[b].XYZ() + mesh_.points[c].XYZ()) / 3.0);
            const double reach = std::max({middle.Distance(mesh_.points[a]), middle.Distance(mesh_.points[b]), middle.Distance(mesh_.points[c])});
            return std::abs(surface.Distance(middle)) <= 2.0 * tolerance_ + reach * sinks;
        };
        const auto& triangles = facet.triangles;
        return most <= limit && std::all_of(triangles.begin(), triangles.end(), isNear) ? std::optional(most) : std::nullopt;
    }

    [[nodiscard]] std::optional<double> TiltOn(const RoundSurface& surface, double side, Index facet, double limit) const {
        return TiltOn(surface, side, facets_[facet], limit);
    }

    [[nodiscard]] double SideOf(const RoundSurface& surface, Index facet) const {
        return surface.Nearest(facets_[facet].middle).second.Dot(facets_[facet].normal) < 0.0 ? -1.0 : 1.0;
    }

    /// True for facets that can be a flat face which was cut off the round part. Its corners lie on
    /// two lines along a shaft, or there are many of them.
    [[nodiscard]] bool CouldBeFlat(const RoundSurface& surface, Index facet) const {
        const auto& points = facets_[facet].points;
        if (points.size() > 4 || surface.kind == Kind::Sphere || surface.kind == Kind::Torus) {
            return points.size() > 4;
        }
        std::vector<double> around;
        for (const Index p : points) {
            const double u = surface.Coordinates(mesh_.points[p]).first;
            around.push_back(around.empty() ? u : u - 2.0 * std::numbers::pi * std::round((u - around.front()) / (2.0 * std::numbers::pi)));
        }
        return Distinct(std::move(around), 0.05 * kDegree).size() <= 2;
    }

    /// All facets around the seed that lie on the surface
    std::vector<Index> Grow(const RoundSurface& surface, double side, Index seed, double limitOfFlats, std::vector<double>* tilts = nullptr) {
        std::vector<Index> region;
        ++stamp_;
        std::vector<Index> open{seed};
        seen_[seed] = stamp_;
        while (!open.empty()) {
            const Index f = open.back();
            open.pop_back();
            const auto tilt = TiltOn(surface, side, f, CouldBeFlat(surface, f) ? limitOfFlats : TiltLimitOf(surface.kind, f));
            if (!tilt) {
                continue;
            }
            region.push_back(f);
            if (tilts && !IsThin(f)) {
                tilts->push_back(*tilt);
            }
            for (const Index other : facets_[f].neighbours) {
                if (seen_[other] != stamp_ && taken_[other] == 0) {
                    seen_[other] = stamp_;
                    open.push_back(other);
                }
            }
        }
        return region;
    }

    [[nodiscard]] std::vector<Index> PointsOf(const std::vector<Index>& facets) const {
        std::vector<Index> points;
        for (const Index f : facets) {
            points.insert(points.end(), facets_[f].points.begin(), facets_[f].points.end());
        }
        std::sort(points.begin(), points.end());
        points.erase(std::unique(points.begin(), points.end()), points.end());
        return points;
    }

    std::optional<RoundRegion> BestAt(Index seed, bool bothWays) {
        std::vector<RoundSurface> guesses;
        const auto near = SmoothNeighbours(seed);
        for (const Index other : near) {
            if (bothWays) {
                GuessSphere(seed, other, guesses);
                continue;
            }
            GuessCylinder(seed, other, guesses);
            for (const Index third : near) {
                if (third > other) {
                    GuessCone(seed, other, third, guesses);
                }
            }
            for (const Index third : SmoothNeighbours(other)) {
                if (third != seed) {
                    GuessCone(seed, other, third, guesses);
                }
            }
        }
        GuessFromPatch(seed, bothWays, guesses);
        std::optional<RoundRegion> best;
        for (auto& guess : guesses) {
            const double side = SideOf(guess, seed);
            auto region = Grow(guess, side, seed, TiltLimit(guess.kind));
            if (region.size() < 3) {
                continue;
            }
            if (!Improve(guess, region)) {
                continue;
            }
            std::vector<double> tilts;
            region = Grow(guess, side, seed, TiltLimit(guess.kind), &tilts);
            // A flat cut off a shaft has its corners on the shaft too, but is wider than the facets.
            if (tilts.size() >= 3) {
                std::nth_element(tilts.begin(), tilts.begin() + static_cast<std::ptrdiff_t>(tilts.size() / 2), tilts.end());
                const bool oneWay = guess.kind == Kind::Cylinder || guess.kind == Kind::Cone;
                const double usual = (oneWay ? 1.7 : 2.8) * tilts[tilts.size() / 2] + 0.3 * kDegree;
                if (usual < TiltLimit(guess.kind)) {
                    region = Grow(guess, side, seed, usual);
                }
            }
            if ((best && region.size() <= best->facets.size()) || !IsConvincing(guess, region)) {
                continue;
            }
            best = RoundRegion{guess, side < 0.0, std::move(region)};
        }
        if (best) {
            MakeEven(best->surface, PointsOf(best->facets));
        }
        return best;
    }

    void GuessCylinder(Index a, Index b, std::vector<RoundSurface>& out) const {
        const gp_Vec axis = facets_[a].normal.Crossed(facets_[b].normal);
        if (axis.Magnitude() < 1.0e-3) {
            return;
        }
        const gp_Ax3 place = PlaceAround(facets_[a].middle, axis);
        std::vector<std::pair<double, double>> flat;
        for (const Index f : {a, b}) {
            for (const Index p : facets_[f].points) {
                const gp_Vec from(place.Location(), mesh_.points[p]);
                flat.emplace_back(from.Dot(gp_Vec(place.XDirection())), from.Dot(gp_Vec(place.YDirection())));
            }
        }
        if (const auto circle = FitCircle(flat)) {
            const auto& [x, y, radius] = *circle;
            const gp_Pnt middle = place.Location().Translated(gp_Vec(place.XDirection()) * x + gp_Vec(place.YDirection()) * y);
            out.push_back({Kind::Cylinder, PlaceAround(middle, axis), radius, 0.0});
        }
    }

    void GuessSphere(Index a, Index b, std::vector<RoundSurface>& out) const {
        const auto points = PointsOf({a, b});
        const gp_Pnt middle = facets_[a].middle;
        double size = 0.0;
        for (const Index p : points) {
            size = std::max(size, middle.Distance(mesh_.points[p]));
        }
        std::array<std::array<double, 4>, 4> m{};
        std::array<double, 4> r{};
        for (const Index p : points) {
            const gp_Vec v = gp_Vec(middle, mesh_.points[p]) / size;
            const std::array<double, 4> row{v.X(), v.Y(), v.Z(), 1.0};
            for (std::size_t i = 0; i < 4; ++i) {
                for (std::size_t k = 0; k < 4; ++k) {
                    m[i][k] += row[i] * row[k];
                }
                r[i] += row[i] * v.SquareMagnitude();
            }
        }
        std::array<double, 4> x{};
        if (points.size() < 4 || !Solve(m, r, x)) {
            return;
        }
        const gp_Vec to(0.5 * x[0], 0.5 * x[1], 0.5 * x[2]);
        const double square = x[3] + to.SquareMagnitude();
        if (square > 0.0) {
            out.push_back({Kind::Sphere, PlaceAround(middle.Translated(to * size), gp_Vec(0, 0, 1)), std::sqrt(square) * size, 0.0});
        }
    }

    void GuessCone(Index a, Index b, Index c, std::vector<RoundSurface>& out) const {
        const std::array<const Facet*, 3> f{&facets_[a], &facets_[b], &facets_[c]};
        // The planes of the facets meet at the tip, and lean the same way from the axis.
        gp_Vec axis = (f[0]->normal - f[1]->normal).Crossed(f[1]->normal - f[2]->normal);
        if (axis.Magnitude() < 1.0e-6) {
            return;
        }
        axis.Normalize();
        std::array<std::array<double, 3>, 3> m{};
        std::array<double, 3> r{};
        for (std::size_t i = 0; i < 3; ++i) {
            m[i] = {f[i]->normal.X(), f[i]->normal.Y(), f[i]->normal.Z()};
            r[i] = f[i]->normal.Dot(gp_Vec(f[0]->middle, f[i]->middle));
        }
        std::array<double, 3> x{};
        if (!Solve(m, r, x)) {
            return;
        }
        const gp_Pnt tip = f[0]->middle.Translated(gp_Vec(x[0], x[1], x[2]));
        if (gp_Vec(tip, f[0]->middle).Dot(axis) < 0.0) {
            axis.Reverse();
        }
        const gp_Pnt corner = mesh_.points[*std::max_element(f[0]->points.begin(), f[0]->points.end(), [&](Index p, Index q) {
            return mesh_.points[p].SquareDistance(tip) < mesh_.points[q].SquareDistance(tip);
        })];
        const auto [z, away] = AlongAndAway(PlaceAround(tip, axis), corner);
        const double angle = std::atan2(away, z);
        if (angle < 0.2 * kDegree || angle > 89.0 * kDegree) {
            return;
        }
        out.push_back({Kind::Cone, PlaceAround(tip.Translated(axis * z), axis), away, angle});
    }

    void GuessFromPatch(Index seed, bool torus, std::vector<RoundSurface>& out) {
        // Facets around the seed that are about as large as it is
        std::vector<Index> patch{seed};
        ++stamp_;
        seen_[seed] = stamp_;
        std::size_t begin = 0;
        // The facets of a rounded edge follow each other in one row, so it takes more steps to get enough.
        for (int ring = 0; ring < 2 || (!torus && ring < 8 && patch.size() < 12 && begin < patch.size()); ++ring) {
            const std::size_t end = patch.size();
            for (std::size_t i = begin; i < end; ++i) {
                for (const Index other : SmoothNeighbours(patch[i])) {
                    const double ratio = facets_[other].area / facets_[seed].area;
                    if (seen_[other] != stamp_ && ratio < 3.0 && ratio > 0.1) {
                        seen_[other] = stamp_;
                        patch.push_back(other);
                    }
                }
            }
            begin = end;
        }
        if (patch.size() < 6 || patch.size() > 60) {
            return;
        }
        if (torus) {
            GuessTorus(seed, patch, out);
        } else {
            GuessConeOver(seed, patch, out);
        }
    }

    /// The same as GuessCone, for many facets that are not lined up with the axis
    void GuessConeOver(Index seed, const std::vector<Index>& patch, std::vector<RoundSurface>& out) const {
        gp_Vec mean;
        for (const Index f : patch) {
            mean += facets_[f].normal / static_cast<double>(patch.size());
        }
        math_Matrix m(1, 3, 1, 3, 0.0);
        std::array<std::array<double, 3>, 3> planes{};
        std::array<double, 3> r{};
        const gp_Pnt middle = facets_[seed].middle;
        for (const Index f : patch) {
            const gp_XYZ n = facets_[f].normal.XYZ();
            const gp_XYZ d = n - mean.XYZ();
            for (int i = 1; i <= 3; ++i) {
                for (int k = 1; k <= 3; ++k) {
                    m(i, k) += d.Coord(i) * d.Coord(k);
                    planes[static_cast<std::size_t>(i - 1)][static_cast<std::size_t>(k - 1)] += n.Coord(i) * n.Coord(k);
                }
                r[static_cast<std::size_t>(i - 1)] += n.Coord(i) * n.Dot(gp_Vec(middle, facets_[f].middle).XYZ());
            }
        }
        const math_Jacobi solver(m);
        std::array<double, 3> x{};
        if (!solver.IsDone()) {
            return;
        }
        int least = 1;
        for (int i = 2; i <= 3; ++i) {
            least = std::abs(solver.Value(i)) < std::abs(solver.Value(least)) ? i : least;
        }
        math_Vector v(1, 3);
        solver.Vector(least, v);
        gp_Vec axis(v(1), v(2), v(3));
        const auto points = PointsOf(patch);
        const auto add = [&](RoundSurface guess) {
            if (Refine(guess, points)) {
                out.push_back(guess);
            }
        };
        const gp_Ax3 place = PlaceAround(middle, axis);
        std::vector<std::pair<double, double>> flat;
        for (const Index p : points) {
            const gp_Vec from(middle, mesh_.points[p]);
            flat.emplace_back(from.Dot(gp_Vec(place.XDirection())), from.Dot(gp_Vec(place.YDirection())));
        }
        if (const auto circle = FitCircle(flat)) {
            const auto& [cx, cy, radius] = *circle;
            add({Kind::Cylinder, PlaceAround(middle.Translated(gp_Vec(place.XDirection()) * cx + gp_Vec(place.YDirection()) * cy), axis),
                 radius, 0.0});
        }
        if (!Solve(planes, r, x)) {
            return;
        }
        const gp_Pnt tip = middle.Translated(gp_Vec(x[0], x[1], x[2]));
        if (gp_Vec(tip, middle).Dot(axis) < 0.0) {
            axis.Reverse();
        }
        const auto [z, away] = AlongAndAway(PlaceAround(tip, axis), middle);
        const double angle = std::atan2(away, z);
        if (angle > 0.2 * kDegree && angle < 89.0 * kDegree) {
            add({Kind::Cone, PlaceAround(tip.Translated(axis * z), axis), away, angle});
        }
    }

    void GuessTorus(Index seed, const std::vector<Index>& patch, std::vector<RoundSurface>& out) const {
        if (patch.size() < 8) {
            return;
        }
        // Every line across a surface that was turned around an axis meets the axis.
        const gp_Pnt middle = facets_[seed].middle;
        const auto points = PointsOf(patch);
        double size = 0.0;
        for (const Index p : points) {
            size = std::max(size, middle.Distance(mesh_.points[p]));
        }
        math_Matrix m(1, 6, 1, 6, 0.0);
        for (const Index f : patch) {
            const gp_Vec n = facets_[f].normal;
            const gp_Vec turn = (gp_Vec(middle, facets_[f].middle) / size).Crossed(n);
            const std::array<double, 6> row{turn.X(), turn.Y(), turn.Z(), n.X(), n.Y(), n.Z()};
            for (int i = 1; i <= 6; ++i) {
                for (int k = 1; k <= 6; ++k) {
                    m(i, k) += row[static_cast<std::size_t>(i - 1)] * row[static_cast<std::size_t>(k - 1)];
                }
            }
        }
        const math_Jacobi solver(m);
        if (!solver.IsDone()) {
            return;
        }
        int least = 1;
        for (int i = 2; i <= 6; ++i) {
            least = std::abs(solver.Value(i)) < std::abs(solver.Value(least)) ? i : least;
        }
        math_Vector v(1, 6);
        solver.Vector(least, v);
        const gp_Vec axis(v(1), v(2), v(3));
        const gp_Vec shift(v(4), v(5), v(6));
        if (axis.Magnitude() < 1.0e-3) {
            return;
        }
        const gp_Pnt on = middle.Translated(axis.Crossed(shift) * (size / axis.SquareMagnitude()));
        const gp_Ax3 place = PlaceAround(on, axis);
        std::vector<std::pair<double, double>> flat;
        for (const Index p : points) {
            flat.push_back(AlongAndAway(place, mesh_.points[p]));
        }
        const auto circle = FitCircle(flat);
        if (!circle) {
            return;
        }
        const auto& [z, major, minor] = *circle;
        RoundSurface guess{Kind::Torus, PlaceAround(on.Translated(gp_Vec(place.Direction()) * z), axis), major, minor};
        if (!(major > 0.0) || major > 100.0 * size || minor > 100.0 * size) {
            return;
        }
        // Facets with three corners lean a little, so the first guess is not exact.
        Refine(guess, points);
        out.push_back(guess);
    }

    [[nodiscard]] static RoundSurface Changed(const RoundSurface& s, const std::array<double, 7>& by) {
        const gp_Vec x(s.place.XDirection());
        const gp_Vec y(s.place.YDirection());
        const gp_Vec z(s.place.Direction());
        RoundSurface out = s;
        out.place = PlaceAround(s.place.Location().Translated(x * by[0] + y * by[1] + z * by[2]), z + x * by[3] + y * by[4]);
        out.radius += by[5];
        out.second += by[6];
        return out;
    }

    /// Least squares over all corners. False when the surface runs away.
    bool Refine(RoundSurface& surface, const std::vector<Index>& points, bool fixRadius = false, bool fixSecond = false) const {
        double size = 0.0;
        for (const Index p : points) {
            size = std::max(size, mesh_.points[points.front()].Distance(mesh_.points[p]));
        }
        const bool turns = surface.kind != Kind::Sphere;
        const bool slides = surface.kind == Kind::Sphere || surface.kind == Kind::Torus;
        const bool hasSecond = surface.kind == Kind::Cone || surface.kind == Kind::Torus;
        const auto error = [&](const RoundSurface& s) {
            double sum = 0.0;
            for (const Index p : points) {
                sum += std::pow(s.Distance(mesh_.points[p]), 2);
            }
            return sum;
        };
        double now = error(surface);
        double damping = 1.0e-6;
        for (int round = 0; round < 25; ++round) {
            const double step = 1.0e-6;
            const std::array<double, 7> scales{size, size, slides ? size : 0.0, turns ? 1.0 : 0.0, turns ? 1.0 : 0.0,
                                               fixRadius ? 0.0 : size, !hasSecond || fixSecond ? 0.0 : surface.kind == Kind::Cone ? 1.0 : size};
            std::array<std::array<double, 7>, 7> a{};
            std::array<double, 7> b{};
            std::array<std::optional<std::pair<RoundSurface, RoundSurface>>, 7> moved;
            for (std::size_t i = 0; i < 7; ++i) {
                if (scales[i] > 0.0) {
                    std::array<double, 7> up{};
                    std::array<double, 7> down{};
                    up[i] = step * scales[i];
                    down[i] = -step * scales[i];
                    moved[i] = {Changed(surface, up), Changed(surface, down)};
                }
            }
            for (const Index p : points) {
                std::array<double, 7> row{};
                for (std::size_t i = 0; i < 7; ++i) {
                    if (moved[i]) {
                        row[i] = (moved[i]->first.Distance(mesh_.points[p]) - moved[i]->second.Distance(mesh_.points[p])) / (2.0 * step);
                    }
                }
                const double d = surface.Distance(mesh_.points[p]);
                for (std::size_t i = 0; i < 7; ++i) {
                    for (std::size_t k = 0; k < 7; ++k) {
                        a[i][k] += row[i] * row[k];
                    }
                    b[i] -= row[i] * d;
                }
            }
            double largest = 0.0;
            for (std::size_t i = 0; i < 7; ++i) {
                largest = std::max(largest, a[i][i]);
            }
            for (std::size_t i = 0; i < 7; ++i) {
                a[i][i] += damping * largest + 1.0e-12;
            }
            std::array<double, 7> x{};
            if (!Solve(a, b, x)) {
                return false;
            }
            for (std::size_t i = 0; i < 7; ++i) {
                x[i] *= scales[i];
            }
            const RoundSurface next = Changed(surface, x);
            const double then = error(next);
            if (!std::isfinite(then)) {
                return false;
            }
            if (then < now) {
                const bool done = now - then < 1.0e-6 * now;
                surface = next;
                now = then;
                damping = std::max(1.0e-12, damping * 0.1);
                if (done) {
                    break;
                }
            } else if ((damping *= 20.0) > 1.0) {
                break;
            }
        }
        return surface.radius > 0.0 && (surface.kind != Kind::Torus || surface.second > 0.0) &&
               (surface.kind != Kind::Cone || (surface.second > 0.05 * kDegree && surface.second < 89.5 * kDegree));
    }

    /// Fits the surface to its facets, and gives a cone a place where its radius is a good reference.
    bool Improve(RoundSurface& surface, const std::vector<Index>& region) const {
        auto points = PointsOf(region);
        if (points.size() > 4000) { // Enough to know it, and each one takes time.
            std::vector<Index> some;
            const std::size_t skip = points.size() / 2000;
            for (std::size_t i = 0; i < points.size(); i += skip) {
                some.push_back(points[i]);
            }
            points = std::move(some);
        }
        if (!Refine(surface, points)) {
            return false;
        }
        if (surface.kind == Kind::Cone || surface.kind == Kind::Cylinder) {
            double low = 1.0e300;
            double high = -1.0e300;
            for (const Index p : points) {
                const double z = AlongAndAway(surface.place, mesh_.points[p]).first;
                low = std::min(low, z);
                high = std::max(high, z);
            }
            const double middle = 0.5 * (low + high);
            surface.place.SetLocation(surface.place.Location().Translated(gp_Vec(surface.place.Direction()) * middle));
            if (surface.kind == Kind::Cone) {
                surface.radius += middle * std::tan(surface.second);
            }
        }
        return surface.radius > 2.0 * tolerance_ && (surface.kind != Kind::Torus || (surface.second > 2.0 * tolerance_ &&
                                                                                    surface.radius > surface.second * 1.0001));
    }

    /// Different values, sorted. Values closer than `gap` are one.
    static std::vector<double> Distinct(std::vector<double> values, double gap) {
        std::sort(values.begin(), values.end());
        std::vector<double> out;
        for (const double v : values) {
            if (out.empty() || v - out.back() > gap) {
                out.push_back(v);
            }
        }
        return out;
    }

    /// The angle from the first place to the last, without the largest gap around
    static double SpanOf(const std::vector<double>& places) {
        double open = 2.0 * std::numbers::pi - (places.empty() ? 0.0 : places.back() - places.front());
        for (std::size_t i = 1; i < places.size(); ++i) {
            open = std::max(open, places[i] - places[i - 1]);
        }
        return 2.0 * std::numbers::pi - open;
    }

    /// Few facets can lie on a round surface by chance. Real ones turn in even steps.
    [[nodiscard]] static bool IsEven(const std::vector<double>& places) {
        if (places.size() > 6 || places.size() < 3) {
            return true;
        }
        double least = 1.0e300;
        double most = 0.0;
        for (std::size_t i = 1; i < places.size(); ++i) {
            least = std::min(least, places[i] - places[i - 1]);
            most = std::max(most, places[i] - places[i - 1]);
        }
        return most <= 3.5 * least;
    }

    [[nodiscard]] bool IsConvincing(const RoundSurface& surface, const std::vector<Index>& region) const {
        const auto points = PointsOf(region);
        std::vector<double> around;
        std::vector<double> along;
        std::vector<double> facing; // Where the facets are around the axis
        for (const Index p : points) {
            const auto [u, v] = surface.Coordinates(mesh_.points[p]);
            around.push_back(u);
            along.push_back(v);
        }
        for (const Index f : region) {
            if (!IsThin(f)) {
                facing.push_back(surface.Coordinates(facets_[f].middle).first);
            }
        }
        constexpr double kGap = 0.05 * kDegree;
        if (surface.kind == Kind::Cylinder || surface.kind == Kind::Cone) {
            const auto steps = Distinct(facing, kGap);
            const auto places = Distinct(around, kGap);
            const double span = SpanOf(steps);
            return steps.size() >= 3 && (span > 15.0 * kDegree || (steps.size() >= 6 && span > 2.0 * kDegree)) &&
                   (steps.size() > 5 || IsEven(places));
        }
        // Both ways round: some corners have to lie inside of the region.
        std::vector<Index> sorted(region);
        std::sort(sorted.begin(), sorted.end());
        std::vector<Index> rim;
        for (const Index f : region) {
            for (const Index other : facets_[f].neighbours) {
                if (!std::binary_search(sorted.begin(), sorted.end(), other)) {
                    std::vector<Index> shared;
                    std::set_intersection(facets_[f].points.begin(), facets_[f].points.end(), facets_[other].points.begin(),
                                          facets_[other].points.end(), std::back_inserter(shared));
                    rim.insert(rim.end(), shared.begin(), shared.end());
                }
            }
        }
        std::sort(rim.begin(), rim.end());
        rim.erase(std::unique(rim.begin(), rim.end()), rim.end());
        const std::size_t inside = points.size() - rim.size();
        if (surface.kind == Kind::Sphere) {
            return region.size() >= 6 && inside >= 1;
        }
        const auto rows = Distinct(along, kGap);
        return region.size() >= 8 && inside >= 2 && rows.size() >= 4 && IsEven(rows);
    }

    /// Rounds the sizes and directions to even values, as they were most likely drawn.
    void MakeEven(RoundSurface& surface, const std::vector<Index>& points) const {
        const auto worst = [&](const RoundSurface& s) {
            double most = 0.0;
            for (const Index p : points) {
                most = std::max(most, std::abs(s.Distance(mesh_.points[p])));
            }
            return most;
        };
        double now = worst(surface);
        const auto attempt = [&](const RoundSurface& next) {
            if (const double then = worst(next); then <= std::max(1.05 * now, 0.25 * tolerance_)) {
                surface = next;
                now = std::max(now, then);
                return true;
            }
            return false;
        };
        const auto straighten = [&]() {
            const gp_Dir axis = surface.place.Direction();
            for (const gp_Dir& main : {gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)}) {
                if (surface.kind != Kind::Sphere && std::abs(axis.Dot(main)) > 0.999999) {
                    RoundSurface next = surface;
                    next.place = PlaceAround(surface.place.Location(), gp_Vec(main) * (axis.Dot(main) < 0.0 ? -1.0 : 1.0));
                    attempt(next);
                }
            }
        };
        const auto even = [](double value, double to) { return std::round(value / to) * to; };
        // A changed size goes with a slightly different place.
        const bool isCone = surface.kind == Kind::Cone;
        bool secondIsEven = false;
        for (const double to : {0.1, 0.01, 0.001}) {
            RoundSurface next = surface;
            next.second = isCone ? even(surface.second / kDegree, to) * kDegree : even(surface.second, to);
            if ((isCone || surface.kind == Kind::Torus) && next.second > 0.0 && Refine(next, points, false, true) && attempt(next)) {
                secondIsEven = true;
                break;
            }
        }
        for (const double to : {0.1, 0.01, 0.001}) {
            RoundSurface next = surface;
            next.radius = even(surface.radius, to); // The radius of a cone depends on where it is measured.
            if (!isCone && next.radius > 0.0 && Refine(next, points, true, secondIsEven) && attempt(next)) {
                break;
            }
        }
        straighten();
        for (const double to : {0.1, 0.01, 0.001}) {
            RoundSurface next = surface;
            const gp_Pnt o = surface.place.Location();
            next.place.SetLocation({even(o.X(), to), even(o.Y(), to), even(o.Z(), to)});
            if (!isCone && attempt(next)) {
                break;
            }
        }
    }

    const ClosedMesh& mesh_;
    std::vector<FlatRegion>& flats_;
    std::vector<Index>& flatOf_;
    double tolerance_;
    std::vector<Facet> facets_;
    std::vector<char> taken_;
    std::vector<int> seen_;
    int stamp_ = 0;
};

} // namespace

std::pair<gp_Pnt, gp_Vec> RoundSurface::Nearest(const gp_Pnt& p) const {
    if (kind == Kind::Plane) {
        const gp_Vec up(place.Direction());
        return {p.Translated(up * -gp_Vec(place.Location(), p).Dot(up)), up};
    }
    if (kind == Kind::Heights) {
        const auto [x, y] = Coordinates(p);
        const auto at = heights->At(x, y);
        const Vec3 foot = heights->PointAt(x, y);
        const gp_Vec normal = gp_Vec(place.Direction()) - gp_Vec(place.XDirection()) * at.slopeX - gp_Vec(place.YDirection()) * at.slopeY;
        return {gp_Pnt(foot.x, foot.y, foot.z), normal.Normalized()};
    }
    const gp_Vec z(place.Direction());
    const gp_Vec from(place.Location(), p);
    if (kind == Kind::Sphere) {
        const double length = from.Magnitude();
        const gp_Vec out = length > 1.0e-12 ? from / length : gp_Vec(place.XDirection());
        return {place.Location().Translated(out * radius), out};
    }
    const double height = from.Dot(z);
    gp_Vec out = from - z * height;
    const double away = out.Magnitude();
    const bool onAxis = away < 1.0e-9 * (1.0 + radius);
    out = onAxis ? gp_Vec(place.XDirection()) : out / away;
    switch (kind) {
    case Kind::Cone: {
        // Along the line of the cone in the half plane of the point, but not past the tip
        const double c = std::cos(second);
        const double s = std::sin(second);
        double t = height * c + (away - radius) * s;
        t = std::max(t, -radius / s);
        const gp_Pnt near = place.Location().Translated(z * (t * c) + out * (radius + t * s));
        const bool tip = radius + t * s < 1.0e-6 * (1.0 + radius);
        return {near, tip ? gp_Vec() : out * c - z * s};
    }
    case Kind::Torus: {
        const gp_Pnt middle = place.Location().Translated(out * radius);
        const gp_Vec tube(middle, p);
        const double length = tube.Magnitude();
        const gp_Vec normal = length > 1.0e-12 ? tube / length : out;
        return {middle.Translated(normal * second), normal};
    }
    default: return {place.Location().Translated(z * height + out * radius), out};
    }
}

double RoundSurface::Distance(const gp_Pnt& p) const {
    if (kind == Kind::Plane) {
        return gp_Vec(place.Location(), p).Dot(gp_Vec(place.Direction()));
    }
    if (kind == Kind::Heights) {
        const auto [foot, normal] = Nearest(p);
        return gp_Vec(foot, p).Dot(normal);
    }
    if (kind == Kind::Sphere) {
        return place.Location().Distance(p) - radius;
    }
    const auto [height, away] = AlongAndAway(place, p);
    switch (kind) {
    case Kind::Cone: return (away - radius) * std::cos(second) - height * std::sin(second);
    case Kind::Torus: return std::hypot(away - radius, height) - second;
    default: return away - radius;
    }
}

std::pair<double, double> RoundSurface::Coordinates(const gp_Pnt& p) const {
    const gp_Vec from(place.Location(), p);
    const double height = from.Dot(gp_Vec(place.Direction()));
    const double x = from.Dot(gp_Vec(place.XDirection()));
    const double y = from.Dot(gp_Vec(place.YDirection()));
    if (kind == Kind::Plane) {
        return {x, y};
    }
    if (kind == Kind::Heights) {
        // From the place below the point, along the slope there, until the surface looks at the point.
        double atX = x, atY = y;
        for (int pass = 0; pass < 60; ++pass) {
            const auto at = heights->At(atX, atY);
            const double share = 1.0 / (1.0 + at.slopeX * at.slopeX + at.slopeY * at.slopeY);
            const double off = ((x - atX) * -at.slopeX + (y - atY) * -at.slopeY + height - at.height) * share;
            const double nextX = x + at.slopeX * off, nextY = y + at.slopeY * off;
            const double moved = std::abs(nextX - atX) + std::abs(nextY - atY);
            atX = nextX;
            atY = nextY;
            if (moved < 1.0e-11) {
                break;
            }
        }
        return {atX, atY};
    }
    const double u = std::atan2(y, x);
    const double away = std::hypot(x, y);
    switch (kind) {
    case Kind::Cone: return {u, height * std::cos(second) + (away - radius) * std::sin(second)};
    case Kind::Sphere: return {u, std::atan2(height, away)};
    case Kind::Torus: return {u, std::atan2(height, away - radius)};
    default: return {u, height};
    }
}

Handle(Geom_Surface) RoundSurface::Make() const {
    switch (kind) {
    case Kind::Cone: return new Geom_ConicalSurface(place, second, radius);
    case Kind::Sphere: return new Geom_SphericalSurface(place, radius);
    case Kind::Torus: return new Geom_ToroidalSurface(place, radius, second);
    case Kind::Plane: return new Geom_Plane(place);
    case Kind::Heights: return SplineOf(*heights);
    default: return new Geom_CylindricalSurface(place, radius);
    }
}

double RoundTolerance(const ClosedMesh& mesh) {
    gp_Pnt low = mesh.points.front();
    gp_Pnt high = low;
    for (const auto& p : mesh.points) {
        low.SetCoord(std::min(low.X(), p.X()), std::min(low.Y(), p.Y()), std::min(low.Z(), p.Z()));
        high.SetCoord(std::max(high.X(), p.X()), std::max(high.Y(), p.Y()), std::max(high.Z(), p.Z()));
    }
    return 2.0 * mesh.tolerance + 2.0e-5 * low.Distance(high);
}

std::vector<RoundRegion> FindRoundRegions(const ClosedMesh& mesh, std::vector<FlatRegion>& flats, std::vector<Index>& flatOf) {
    if (mesh.points.empty()) {
        return {};
    }
    return Finder(mesh, flats, flatOf).Run();
}

} // namespace spark3d::kernel
