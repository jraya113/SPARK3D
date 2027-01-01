#include "ransac.hpp"

#include "region_fits.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

// Divides a scan into regions with one shape each.
namespace spark3d::scan {

namespace {

/// How far two shapes are apart at the points, whichever side counts as outside
double Apart(const FittedShape& one, const FittedShape& other, const std::vector<Sample>& samples) {
    double same = 0.0, turned = 0.0;
    for (const auto& s : samples) {
        const double a = one.Distance(s.point), b = other.Distance(s.point);
        same = std::max(same, std::abs(a - b));
        turned = std::max(turned, std::abs(a + b));
    }
    return std::min(same, turned);
}

} // namespace

bool IsRingEnough(const FittedShape& shape, const std::vector<Sample>& samples) {
    if (shape.kind != RegionKind::Ring) {
        return true;
    }
    constexpr double kLeastTurn = 0.6; // Radians
    double cosines = 0.0, sines = 0.0;
    std::vector<double> turns;
    for (const auto& s : samples) {
        const Vec3 d = Minus(s.point, shape.origin);
        const double along = Dot(d, shape.axis);
        turns.push_back(std::atan2(along, Norm(Cross(d, shape.axis)) - shape.radius));
        cosines += std::cos(turns.back());
        sines += std::sin(turns.back());
    }
    const double middle = std::atan2(sines, cosines);
    const auto wide = std::count_if(turns.begin(), turns.end(), [middle](double turn) {
        return std::abs(std::remainder(turn - middle, 2.0 * std::numbers::pi)) > 0.35 * kLeastTurn;
    });
    return 10 * wide > static_cast<std::ptrdiff_t>(turns.size());
}

bool IsBetter(const FittedShape& shape, const std::optional<FittedShape>& simpler, const std::vector<Sample>& samples, double error) {
    if (!simpler) {
        return true;
    }
    if (simpler->kind == RegionKind::Ball && (shape.kind == RegionKind::Cylinder || shape.kind == RegionKind::Cone)) {
        return shape.error < 1.05 * simpler->error; // A narrow band around an axis fits a ball just as well, but is hardly ever one.
    }
    if (shape.error > 0.95 * simpler->error) {
        return false;
    }
    if (simpler->kind == RegionKind::Cylinder && shape.kind == RegionKind::Cone) {
        return Apart(*simpler, shape, samples) > 0.8 * error; // A short rounded edge also lies on a slim cone.
    }
    if (simpler->kind != RegionKind::Plane) {
        return true;
    }
    // Rounded edges beside a flat face pull it to a cone that is hardly one.
    constexpr double kNearlyFlat = 1.5; // Half of the angle, 86 degrees
    if (shape.kind == RegionKind::Cone && shape.halfAngle > kNearlyFlat) {
        return false;
    }
    return Apart(*simpler, shape, samples) > 0.8 * error;
}

double ScanMesh::ErrorFor(const FindOptions& options) const {
    return options.error > 0.0 ? options.error : std::max(3.0 * scatter_, (isExact_ ? 2.0e-4 : 2.0e-5) * size_);
}

Region ScanMesh::FitOne(const std::vector<Sample>& points, std::optional<RegionKind> kind) const {
    Region region;
    if (points.size() < (isExact_ ? 3 : 20)) {
        return region;
    }
    const double error = ErrorFor({});
    std::optional<FittedShape> best;
    for (const auto each : kKinds) {
        if (kind.value_or(each) != each) {
            continue;
        }
        std::optional<FittedShape> start = Guess(each, points);
        if (each == RegionKind::Ring) {
            SearchOptions search;
            search.distance = 2.0 * error;
            search.gap = 10.0 * spacing_;
            search.leastCosine = 0.9;
            search.least = points.size() / 3;
            search.onlyRings = true;
            const std::size_t stride = points.size() / 5000 + 1; // Enough to find where a single ring is
            std::vector<Sample> some;
            for (std::size_t i = 0; i < points.size(); i += stride) {
                some.push_back(points[i]);
            }
            search.least /= stride;
            const auto found = best && best->error < 0.5 * error ? std::vector<FoundShape>{} : SearchShapes(some, search, {});
            start = found.empty() ? std::nullopt : std::optional(found.front().shape);
        }
        auto fitted = start ? Refine(*start, points) : std::nullopt;
        if (!fitted && start && isExact_ && each == RegionKind::Plane) {
            fitted = start; // A single triangle is too little to refine, but its plane is exact.
        }
        if (fitted && isExact_ && kind) {
            // Crumbs that joined the face at its edges would pull it aside.
            for (const double reach : {4.0 * error, error}) {
                std::vector<Sample> close;
                std::copy_if(points.begin(), points.end(), std::back_inserter(close),
                             [&](const Sample& s) { return std::abs(fitted->Distance(s.point)) < reach; });
                if (close.size() == points.size() || 2 * close.size() < points.size() || close.size() < 3) {
                    break;
                }
                if (const auto better = Refine(*fitted, close)) {
                    fitted = better;
                }
            }
        }
        if (fitted && (kind || (fitted->error < 0.5 * error && IsRingEnough(*fitted, points))) && (kind || IsBetter(*fitted, best, points, error))) {
            best = fitted;
        }
    }
    if (best && best->kind != RegionKind::Plane) {
        // A flat face with small errors, or one that bends a little, also lies on some huge ball.
        constexpr double kHuge = 20.0;
        constexpr double kFlatEnough = 5.0e-4; // Of its width
        Vec3 low = points.front().point, high = low;
        for (const auto& [p, normal] : points) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        const double width = Norm(Minus(high, low));
        std::vector<Sample> close; // Without crumbs that joined the face at its edges
        std::copy_if(points.begin(), points.end(), std::back_inserter(close), [&](const Sample& s) { return std::abs(best->Distance(s.point)) < error; });
        const auto start = close.size() < 3 ? std::nullopt : Guess(RegionKind::Plane, close);
        if (const auto flat = start ? Refine(*start, close) : std::nullopt) {
            const bool isHuge = isExact_ && std::max(best->radius, best->tubeRadius) > kHuge * width;
            if ((isHuge && flat->error < error) || Apart(*flat, *best, close) < kFlatEnough * width) {
                best = flat;
            }
        }
    }
    region.shape = best.value_or(FittedShape{});
    if (best && best->kind != RegionKind::Plane) {
        const double step = std::max(1.0e-6 * size_, 1.0e-9);
        double outwards = 0.0;
        for (const auto& [point, normal] : points) {
            outwards += best->Distance(Add(point, normal, step)) > best->Distance(point) ? 1.0 : -1.0;
        }
        region.hollow = outwards < 0.0;
    }
    return region;
}

Regions ScanMesh::Fit(std::vector<int> of, const std::vector<std::optional<RegionKind>>& kinds) const {
    of.resize(corners_.size(), 0);
    int most = -1;
    for (auto& each : of) {
        each = std::max(0, each);
        most = std::max(most, each);
    }
    std::vector<int> all(static_cast<std::size_t>(most + 1));
    std::iota(all.begin(), all.end(), 0);
    return FitSome({}, std::move(of), all, kinds);
}

std::vector<std::vector<Sample>> ScanMesh::SamplesOf(const std::vector<int>& of, const std::vector<char>& wanted) const {
    std::vector<std::vector<Sample>> samples(wanted.size());
    if (isExact_) {
        // Every corner is on the face, also at its edges, and there is often no other.
        for (std::size_t t = 0; t < corners_.size(); ++t) {
            if (wanted[static_cast<std::size_t>(of[t])] && areas_[t] > 0.0) {
                const Vec3 normal = NormalOf(t);
                for (const auto i : corners_[t]) {
                    samples[static_cast<std::size_t>(of[t])].push_back({points_[i], normal});
                }
            }
        }
        return samples;
    }
    // A point whose triangles belong to several regions says little about each of them.
    constexpr int kOpen = -2;
    std::vector<int> owner(points_.size(), kOpen);
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        for (const auto i : corners_[t]) {
            owner[i] = owner[i] == kOpen || owner[i] == of[t] ? of[t] : kNone;
        }
    }
    std::vector<std::vector<Sample>> rough(wanted.size());
    for (std::size_t i = 0; i < points_.size(); ++i) {
        if (owner[i] >= 0 && wanted[static_cast<std::size_t>(owner[i])]) {
            auto& list = around_[i].crease ? rough : samples;
            list[static_cast<std::size_t>(owner[i])].push_back({points_[i], around_[i].normal});
        }
    }
    for (std::size_t r = 0; r < samples.size(); ++r) {
        if (samples[r].size() < 20) {
            samples[r] = std::move(rough[r]);
        }
    }
    return samples;
}

Regions ScanMesh::FitSome(const Regions& before, std::vector<int> of, const std::vector<int>& changed,
                          const std::vector<std::optional<RegionKind>>& kinds) const {
    std::size_t count = before.regions.size();
    for (const int each : changed) {
        count = std::max(count, static_cast<std::size_t>(each) + 1);
    }
    std::vector<char> isChanged(count, 0);
    for (const int each : changed) {
        isChanged[static_cast<std::size_t>(each)] = 1;
    }
    std::vector<double> areas(count, 0.0);
    std::vector<char> isThere(count, 0);
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        areas[static_cast<std::size_t>(of[t])] += areas_[t];
        isThere[static_cast<std::size_t>(of[t])] = 1;
    }
    const auto samples = SamplesOf(of, isChanged);
    Regions out;
    out.noise = scatter_;
    std::vector<int> now(count, kNone);
    for (std::size_t r = 0; r < count; ++r) {
        if (!isThere[r]) {
            continue;
        }
        now[r] = static_cast<int>(out.regions.size());
        Region region;
        if (!isChanged[r]) {
            region = before.regions[r];
        } else if (const auto kind = r < kinds.size() ? kinds[r] : std::nullopt; kind != RegionKind::Free) {
            region = FitOne(samples[r], kind);
        }
        region.area = areas[r];
        out.regions.push_back(region);
    }
    for (auto& each : of) {
        each = now[static_cast<std::size_t>(each)];
    }
    out.of = std::move(of);
    return out;
}

Regions ScanMesh::Join(const Regions& regions, const std::vector<int>& which) const {
    if (which.size() < 2) {
        return regions;
    }
    const int to = *std::min_element(which.begin(), which.end());
    auto of = regions.of;
    for (auto& each : of) {
        each = std::find(which.begin(), which.end(), each) != which.end() ? to : each;
    }
    return FitSome(regions, std::move(of), {to}, {});
}

Regions ScanMesh::Treat(const Regions& regions, int which, std::optional<RegionKind> as) const {
    std::vector<std::optional<RegionKind>> kinds(regions.regions.size());
    kinds.at(static_cast<std::size_t>(which)) = as;
    return FitSome(regions, regions.of, {which}, kinds);
}

Result<Regions> ScanMesh::Split(const Regions& regions, int which, const Progress& progress) const {
    using Out = Result<Regions>;
    if (!CanFindRegions()) {
        return Out::Failure("This build cannot find regions in a scan");
    }
    std::vector<char> inside(points_.size(), 0);
    double area = 0.0;
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (regions.of[t] == which) {
            area += areas_[t];
            for (const auto i : corners_[t]) {
                inside[i] = 1;
            }
        }
    }
    FindOptions options;
    options.smallest = 0.02 * area;
    std::vector<FittedShape> shapes;
    const auto found = FindIn(inside, options, 0.6 * ErrorFor({}), shapes, progress);
    if (found.empty()) {
        return Out::Failure("Stopped");
    }
    auto of = regions.of;
    std::vector<std::optional<RegionKind>> kinds(regions.regions.size());
    const int first = static_cast<int>(kinds.size());
    std::vector<int> changed;
    for (std::size_t t = 0; t < of.size(); ++t) {
        if (of[t] == which && found[t] >= 0) {
            of[t] = first + found[t];
        }
    }
    for (const auto& shape : shapes) {
        changed.push_back(static_cast<int>(kinds.size()));
        kinds.emplace_back(shape.kind);
    }
    if (std::find(of.begin(), of.end(), which) != of.end()) {
        changed.push_back(which);
        kinds[static_cast<std::size_t>(which)] = regions.regions[static_cast<std::size_t>(which)].shape.kind;
    }
    if (changed.empty()) {
        return Out::Success(regions);
    }
    auto out = FitSome(regions, std::move(of), changed, kinds);
    return Out::Success(out.regions.size() > regions.regions.size() ? std::move(out) : regions);
}

int ScanMesh::TriangleAt(const Vec3& place) const {
    int best = kNone;
    double nearest = std::numeric_limits<double>::max();
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        const auto& c = corners_[t];
        const Vec3 middle = Times(Add(Add(points_[c[0]], points_[c[1]]), points_[c[2]]), 1.0 / 3.0);
        const Vec3 d = Minus(middle, place);
        if (const double square = Dot(d, d); square < nearest) {
            nearest = square;
            best = static_cast<int>(t);
        }
    }
    return best;
}

Regions ScanMesh::Paint(const Regions& regions, const Vec3& place, double radius, int to) const {
    const int start = TriangleAt(place);
    if (start < 0) {
        return regions;
    }
    auto of = regions.of;
    to = to < 0 ? static_cast<int>(regions.regions.size()) : to;
    std::vector<int> changed{to};
    std::vector<char> seen(corners_.size(), 0);
    std::vector<int> front{start};
    seen[static_cast<std::size_t>(start)] = 1;
    for (std::size_t at = 0; at < front.size(); ++at) {
        const auto t = static_cast<std::size_t>(front[at]);
        if (std::find(changed.begin(), changed.end(), of[t]) == changed.end()) {
            changed.push_back(of[t]);
        }
        of[t] = to;
        for (const int n : beside_[t]) {
            if (n < 0 || seen[static_cast<std::size_t>(n)]) {
                continue;
            }
            const auto& c = corners_[static_cast<std::size_t>(n)];
            const Vec3 middle = Times(Add(Add(points_[c[0]], points_[c[1]]), points_[c[2]]), 1.0 / 3.0);
            if (Norm(Minus(middle, place)) <= radius) {
                seen[static_cast<std::size_t>(n)] = 1;
                front.push_back(n);
            }
        }
    }
    // The regions that lost triangles keep their kind.
    std::vector<std::optional<RegionKind>> kinds;
    for (const auto& region : regions.regions) {
        kinds.emplace_back(region.shape.kind);
    }
    kinds.resize(std::max(kinds.size(), static_cast<std::size_t>(to) + 1));
    kinds[static_cast<std::size_t>(to)] = std::nullopt;
    return FitSome(regions, std::move(of), changed, kinds);
}

} // namespace spark3d::scan
