#include "round_region_parts.hpp"

#include <gp_Dir.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <utility>
#include <vector>

// Which finds are real, and which triangles belong to them.
namespace spark3d::kernel::round_regions {

void Finder::TakeMixedFacets(std::vector<RoundRegion>& regions) {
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

void Finder::AdoptTriangles(std::vector<RoundRegion>& regions) const {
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

void Finder::DropChanceFinds(std::vector<RoundRegion>& regions) const {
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

std::vector<RoundRegion> Finder::Joined(std::vector<RoundRegion> regions) const {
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

std::vector<double> Finder::Distinct(std::vector<double> values, double gap) {
    std::sort(values.begin(), values.end());
    std::vector<double> out;
    for (const double v : values) {
        if (out.empty() || v - out.back() > gap) {
            out.push_back(v);
        }
    }
    return out;
}

double Finder::SpanOf(const std::vector<double>& places) {
    double open = 2.0 * std::numbers::pi - (places.empty() ? 0.0 : places.back() - places.front());
    for (std::size_t i = 1; i < places.size(); ++i) {
        open = std::max(open, places[i] - places[i - 1]);
    }
    return 2.0 * std::numbers::pi - open;
}

bool Finder::IsEven(const std::vector<double>& places) {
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

bool Finder::IsConvincing(const RoundSurface& surface, const std::vector<Index>& region) const {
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

void Finder::MakeEven(RoundSurface& surface, const std::vector<Index>& points) const {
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

} // namespace spark3d::kernel::round_regions
