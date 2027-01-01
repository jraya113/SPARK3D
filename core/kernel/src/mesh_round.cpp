#include "mesh_round.hpp"

#include "round_region_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

// Finds the round surfaces that a mesh was made from.
namespace spark3d::kernel::round_regions {

Finder::Finder(const ClosedMesh& mesh, std::vector<FlatRegion>& flats, std::vector<Index>& flatOf)
    : mesh_(mesh), flats_(flats), flatOf_(flatOf), tolerance_(RoundTolerance(mesh)), facets_(flats.size()), taken_(flats.size(), 0), seen_(flats.size(), 0) {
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

std::vector<RoundRegion> Finder::Run() {
    std::vector<Index> order(facets_.size());
    std::iota(order.begin(), order.end(), Index{0});
    std::stable_sort(order.begin(), order.end(), [this](Index a, Index b) { return facets_[a].area > facets_[b].area; });
    std::vector<RoundRegion> found;
    constexpr int kMostMisses = 3000; // A scan has no round parts, and would only take time.
    // Each row of facets around a ball or a tube lies on a cone too, and a few facets of a shaft lie on
    // some very large ball. So the large balls and tubes come first, and for the small ones the kind
    // that takes more facets wins.
    constexpr std::size_t kMany = 30;
    enum class Pass { LargeBothWays,
                      OneWay,
                      BothWays };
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

double Finder::TiltLimitOf(Kind kind, Index facet) const {
    const bool bothWays = kind == Kind::Sphere || kind == Kind::Torus;
    return bothWays && facets_[facet].points.size() == 3 ? 1.5 * kMostTiltBothWays : TiltLimit(kind);
}

std::vector<Index> Finder::SmoothNeighbours(Index facet) const {
    std::vector<Index> out;
    for (const Index other : facets_[facet].neighbours) {
        if (taken_[other] == 0 && !IsThin(other) && Angle(facets_[facet].normal, facets_[other].normal) <= 2.0 * kMostTiltBothWays) {
            out.push_back(other);
        }
    }
    return out;
}

std::optional<double> Finder::TiltOn(const RoundSurface& surface, double side, const Facet& facet, double limit) const {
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

bool Finder::CouldBeFlat(const RoundSurface& surface, Index facet) const {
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

std::vector<Index> Finder::Grow(const RoundSurface& surface, double side, Index seed, double limitOfFlats, std::vector<double>* tilts) {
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

} // namespace spark3d::kernel::round_regions

namespace spark3d::kernel {

using namespace round_regions;

std::vector<RoundRegion> FindRoundRegions(const ClosedMesh& mesh, std::vector<FlatRegion>& flats, std::vector<Index>& flatOf) {
    if (mesh.points.empty()) {
        return {};
    }
    return Finder(mesh, flats, flatOf).Run();
}

} // namespace spark3d::kernel
