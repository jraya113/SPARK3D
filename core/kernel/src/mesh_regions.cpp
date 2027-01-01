#include "mesh_shape_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numeric>
#include <utility>
#include <vector>

// The flat regions of a mesh, its separate parts, and its hollows.
namespace spark3d::kernel::mesh_parts {

namespace {

/// Six times the volume inside each part. Negative when its triangles face inwards.
std::vector<double> PartVolumes(const ClosedMesh& mesh) {
    std::vector<double> volumes(static_cast<std::size_t>(mesh.partCount), 0.0);
    const gp_Pnt origin = mesh.points.front();
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        const auto& [a, b, c] = mesh.corners[t];
        volumes[static_cast<std::size_t>(mesh.parts[t])] +=
            gp_Vec(origin, mesh.points[a]).DotCross(gp_Vec(origin, mesh.points[b]), gp_Vec(origin, mesh.points[c]));
    }
    return volumes;
}

/// How often a ray from `from` passes through each part. An odd number means that it starts inside.
std::vector<int> CountCrossings(const ClosedMesh& mesh, const gp_Pnt& from) {
    // An odd direction, so that the ray hardly ever meets an edge.
    const gp_Vec ray(0.5377, 0.2718, 0.7981);
    std::vector<int> crossings(static_cast<std::size_t>(mesh.partCount), 0);
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        const auto& [a, b, c] = mesh.corners[t];
        const gp_Vec u(mesh.points[a], mesh.points[b]);
        const gp_Vec v(mesh.points[a], mesh.points[c]);
        const gp_Vec p = ray.Crossed(v);
        const double det = u.Dot(p);
        if (det == 0.0) {
            continue;
        }
        const gp_Vec s(mesh.points[a], from);
        const double x = s.Dot(p) / det;
        const gp_Vec q = s.Crossed(u);
        const double y = ray.Dot(q) / det;
        if (x >= 0.0 && y >= 0.0 && x + y <= 1.0 && v.Dot(q) / det > 0.0) {
            ++crossings[static_cast<std::size_t>(mesh.parts[t])];
        }
    }
    return crossings;
}

} // namespace

} // namespace spark3d::kernel::mesh_parts

namespace spark3d::kernel {

using namespace mesh_parts;

std::vector<int> FindCavities(ClosedMesh& mesh) {
    const auto volumes = PartVolumes(mesh);
    std::vector<int> owners(volumes.size(), -1);
    std::vector<char> turn(volumes.size(), 0);
    std::vector<Index> anyTriangle(volumes.size(), 0);
    for (Index t = 0; t < mesh.corners.size(); ++t) {
        anyTriangle[static_cast<std::size_t>(mesh.parts[t])] = t;
    }
    for (std::size_t part = 0; part < volumes.size(); ++part) {
        if (volumes[part] >= 0.0) {
            continue;
        }
        // Facing inwards is right for a hollow space. Otherwise the whole part is inside out.
        const auto crossings = CountCrossings(mesh, mesh.points[mesh.corners[anyTriangle[part]][0]]);
        for (std::size_t other = 0; other < volumes.size(); ++other) {
            const bool closer = owners[part] < 0 || volumes[other] < volumes[static_cast<std::size_t>(owners[part])];
            if (other != part && volumes[other] > 0.0 && crossings[other] % 2 == 1 && closer) {
                owners[part] = static_cast<int>(other);
            }
        }
        turn[part] = owners[part] < 0 ? 1 : 0;
    }
    if (std::any_of(turn.begin(), turn.end(), [](char t) { return t != 0; })) {
        for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
            if (turn[static_cast<std::size_t>(mesh.parts[t])] != 0) {
                std::swap(mesh.corners[t][1], mesh.corners[t][2]);
            }
        }
        static_cast<void>(FindTwins(mesh)); // It was closed before, so it still is.
    }
    return owners;
}

namespace {

/// Finds the flat regions of a closed mesh
class FlatRegionFinding {
public:
    FlatRegionFinding(const ClosedMesh& mesh, std::vector<Index>& regionOf) : mesh_(mesh), regionOf_(regionOf) {}

    std::vector<FlatRegion> Run();

private:
    void GrowRegions();
    void GrowSeed();
    void CollectRegions();

    const ClosedMesh& mesh_;
    std::vector<Index>& regionOf_;
    Index count_ = 0;
    double flat_ = 0.0;
    std::vector<double> areas_;
    std::vector<Index> longest_;
    std::vector<char> sliver_;
    std::vector<Index> order_;
    double kSameDirection_ = 0.999998; // Cosine of 0.11 degrees
    std::vector<Index> planeOf_;
    std::vector<Index> passed_;
    std::vector<Index> open_;
    std::vector<Index> waiting_;
    std::vector<FlatRegion> regions_;
};

std::vector<FlatRegion> FlatRegionFinding::Run() {
    count_ = static_cast<Index>(mesh_.corners.size());
    flat_ = mesh_.Flatness();
    areas_ = std::vector<double>(count_);
    longest_ = std::vector<Index>(count_); // The longest half-edge of each triangle
    sliver_ = std::vector<char>(count_);
    for (Index t = 0; t < count_; ++t) {
        areas_[t] = mesh_.AreaVector(t).Magnitude();
        const auto length = [this](Index half) { return mesh_.points[mesh_.From(half)].Distance(mesh_.points[mesh_.To(half)]); };
        longest_[t] = std::max({3 * t, 3 * t + 1, 3 * t + 2}, [&](Index a, Index b) { return length(a) < length(b); });
        sliver_[t] = 2.0 * areas_[t] <= flat_ * length(longest_[t]) ? 1 : 0;
    }
    // Large triangles know their plane best, and slivers do not know it at all.
    order_ = std::vector<Index>(count_);
    std::iota(order_.begin(), order_.end(), Index{0});
    std::stable_sort(order_.begin(), order_.end(), [this](Index a, Index b) { return areas_[a] > areas_[b]; });

    planeOf_ = std::vector<Index>(count_, kNone); // The triangle that gives the plane
    passed_ = std::vector<Index>(count_, kNone);  // Slivers that the search went through, and for which plane
    GrowRegions();

    // A sliver goes to the triangle at its longest side. Its third corner lies on that side, so
    // the outline stays straight there. On any other side the outline would fold back on itself.
    std::copy_if(order_.begin(), order_.end(), std::back_inserter(waiting_), [&](Index t) { return sliver_[t] != 0; });
    GrowSeed();

    // Each connected piece of a plane is a face of its own.
    regionOf_.assign(count_, kNone);
    CollectRegions();
    return regions_;
}

void FlatRegionFinding::GrowRegions() {
    for (const Index seed : order_) {
        if (planeOf_[seed] != kNone || sliver_[seed] != 0) {
            continue;
        }
        const gp_Pnt origin = mesh_.points[mesh_.corners[seed][0]];
        const gp_Vec normal = mesh_.AreaVector(seed) / areas_[seed];
        const auto fits = [&](Index t) {
            return std::all_of(mesh_.corners[t].begin(), mesh_.corners[t].end(), [&](Index p) {
                       return std::abs(gp_Vec(origin, mesh_.points[p]).Dot(normal)) <= flat_;
                   }) &&
                   (sliver_[t] != 0 || mesh_.AreaVector(t).Dot(normal) >= kSameDirection_ * areas_[t]);
        };
        planeOf_[seed] = seed;
        open_.assign(1, seed);
        while (!open_.empty()) {
            const Index t = open_.back();
            open_.pop_back();
            for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                const Index other = mesh_.twins[half] / 3;
                if (planeOf_[other] != kNone || passed_[other] == seed || !fits(other)) {
                    continue;
                }
                (sliver_[other] != 0 ? passed_ : planeOf_)[other] = seed;
                open_.push_back(other);
            }
        }
    }
}

void FlatRegionFinding::GrowSeed() {
    for (bool anySide = false; !waiting_.empty();) {
        std::vector<Index> rest;
        for (const Index t : waiting_) {
            Index plane = planeOf_[mesh_.twins[longest_[t]] / 3];
            for (Index half = 3 * t; anySide && plane == kNone && half < 3 * t + 3; ++half) {
                plane = planeOf_[mesh_.twins[half] / 3];
            }
            planeOf_[t] = plane;
            if (plane == kNone) {
                rest.push_back(t);
            }
        }
        if (rest.size() == waiting_.size()) {
            if (anySide) {
                planeOf_[rest.front()] = rest.front(); // Nothing but slivers here
            }
            anySide = true;
        } else {
            anySide = false;
        }
        waiting_ = std::move(rest);
        std::erase_if(waiting_, [&](Index t) { return planeOf_[t] != kNone; });
    }
}

void FlatRegionFinding::CollectRegions() {
    for (Index first = 0; first < count_; ++first) {
        if (regionOf_[first] != kNone) {
            continue;
        }
        const auto id = static_cast<Index>(regions_.size());
        gp_Vec sum;
        gp_Vec slivers;
        const auto add = [&](Index t) { (sliver_[t] != 0 ? slivers : sum) += mesh_.AreaVector(t); };
        add(first);
        regionOf_[first] = id;
        open_.assign(1, first);
        while (!open_.empty()) {
            const Index t = open_.back();
            open_.pop_back();
            for (Index half = 3 * t; half < 3 * t + 3; ++half) {
                const Index other = mesh_.twins[half] / 3;
                if (regionOf_[other] == kNone && planeOf_[other] == planeOf_[first]) {
                    regionOf_[other] = id;
                    add(other);
                    open_.push_back(other);
                }
            }
        }
        // A sliver may belong to the face next door, so it only counts where there is nothing else.
        sum = sum.Magnitude() > 0.0 ? sum : slivers;
        const double size = sum.Magnitude();
        regions_.push_back({mesh_.points[mesh_.corners[planeOf_[first]][0]], size > 0.0 ? sum / size : gp_Vec(0.0, 0.0, 1.0),
                            mesh_.parts[first]});
    }
}

} // namespace

std::vector<FlatRegion> FindFlatRegions(const ClosedMesh& mesh, std::vector<Index>& regionOf) {
    return FlatRegionFinding(mesh, regionOf).Run();
}

bool TakeApart(const ClosedMesh& mesh, const std::vector<char>& bad, std::vector<FlatRegion>& regions,
               std::vector<Index>& regionOf) {
    std::vector<char> reused(bad.size(), 0); // The first triangle keeps the number of its region
    bool any = false;
    for (Index t = 0; t < regionOf.size(); ++t) {
        const Index old = regionOf[t];
        if (old >= bad.size() || bad[old] == 0) {
            continue;
        }
        const gp_Vec area = mesh.AreaVector(t);
        const double size = area.Magnitude();
        const FlatRegion single{mesh.points[mesh.corners[t][0]], size > 0.0 ? area / size : regions[old].normal,
                                mesh.parts[t]};
        if (reused[old] == 0) {
            reused[old] = 1;
            regions[old] = single;
        } else {
            regionOf[t] = static_cast<Index>(regions.size());
            regions.push_back(single);
            any = true;
        }
    }
    return any;
}

} // namespace spark3d::kernel
