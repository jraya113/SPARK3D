#include "spark3d/bim/spatial_index.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numeric>

namespace spark3d::bim {

namespace {

Aabb3 MergeBounds(const Aabb3& a, const Aabb3& b) {
    return {
        {std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z)},
        {std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z)},
    };
}

bool AabbIntersects(const Aabb3& a, const Aabb3& b, double tol = 0.0) {
    return (a.min.x - tol <= b.max.x && a.max.x + tol >= b.min.x) &&
           (a.min.y - tol <= b.max.y && a.max.y + tol >= b.min.y) &&
           (a.min.z - tol <= b.max.z && a.max.z + tol >= b.min.z);
}

bool RayIntersectsAabb(
    const Vec3& origin,
    const Vec3& invDir,
    const Aabb3& box,
    double maxT,
    double& outTMin) {
    const double tx1 = (box.min.x - origin.x) * invDir.x;
    const double tx2 = (box.max.x - origin.x) * invDir.x;
    double tmin = std::min(tx1, tx2);
    double tmax = std::max(tx1, tx2);

    const double ty1 = (box.min.y - origin.y) * invDir.y;
    const double ty2 = (box.max.y - origin.y) * invDir.y;
    tmin = std::max(tmin, std::min(ty1, ty2));
    tmax = std::min(tmax, std::max(ty1, ty2));

    const double tz1 = (box.min.z - origin.z) * invDir.z;
    const double tz2 = (box.max.z - origin.z) * invDir.z;
    tmin = std::max(tmin, std::min(tz1, tz2));
    tmax = std::min(tmax, std::max(tz1, tz2));

    if (tmax < 0.0 || tmin > tmax || tmin > maxT) {
        return false;
    }
    outTMin = std::max(0.0, tmin);
    return true;
}

} // namespace

void BimSpatialIndex::Clear() {
    items_.clear();
    nodes_.clear();
}

void BimSpatialIndex::Build(const std::vector<IfcElement>& elements) {
    Clear();
    if (elements.empty()) return;

    items_.reserve(elements.size());
    for (std::size_t i = 0; i < elements.size(); ++i) {
        const auto& el = elements[i];
        items_.push_back({
            i,
            el.globalId,
            el.type,
            el.bounds,
            el.bounds.Center(),
        });
    }
    nodes_.reserve(elements.size() * 2);
    (void)BuildRecursive(0, items_.size());
}

std::uint32_t BimSpatialIndex::BuildRecursive(std::size_t begin, std::size_t end) {
    const auto nodeIdx = static_cast<std::uint32_t>(nodes_.size());
    nodes_.emplace_back();

    Aabb3 box = items_[begin].bounds;
    Aabb3 centerBox{items_[begin].center, items_[begin].center};
    for (std::size_t i = begin + 1; i < end; ++i) {
        box = MergeBounds(box, items_[i].bounds);
        centerBox = MergeBounds(centerBox, {items_[i].center, items_[i].center});
    }
    nodes_[nodeIdx].bounds = box;

    const std::size_t count = end - begin;
    if (count <= kLeafCapacity) {
        nodes_[nodeIdx].isLeaf = true;
        nodes_[nodeIdx].left = static_cast<std::uint32_t>(begin);
        nodes_[nodeIdx].right = static_cast<std::uint32_t>(count);
        return nodeIdx;
    }

    // Split along longest centroid extent
    const double sx = centerBox.SizeX();
    const double sy = centerBox.SizeY();
    const double sz = centerBox.SizeZ();
    int axis = 0;
    if (sy >= sx && sy >= sz) axis = 1;
    else if (sz >= sx && sz >= sy) axis = 2;

    const std::size_t mid = begin + count / 2;
    std::nth_element(
        items_.begin() + static_cast<std::ptrdiff_t>(begin),
        items_.begin() + static_cast<std::ptrdiff_t>(mid),
        items_.begin() + static_cast<std::ptrdiff_t>(end),
        [axis](const Item& a, const Item& b) {
            if (axis == 0) return a.center.x < b.center.x;
            if (axis == 1) return a.center.y < b.center.y;
            return a.center.z < b.center.z;
        });

    const std::uint32_t leftChild = BuildRecursive(begin, mid);
    const std::uint32_t rightChild = BuildRecursive(mid, end);
    nodes_[nodeIdx].isLeaf = false;
    nodes_[nodeIdx].left = leftChild;
    nodes_[nodeIdx].right = rightChild;
    return nodeIdx;
}

std::vector<std::size_t> BimSpatialIndex::QueryAabb(const Aabb3& queryBox) const {
    std::vector<std::size_t> out;
    if (nodes_.empty()) return out;
    QueryRecursive(0, queryBox, out);
    return out;
}

void BimSpatialIndex::QueryRecursive(
    std::uint32_t nodeIdx,
    const Aabb3& box,
    std::vector<std::size_t>& out) const {
    const Node& n = nodes_[nodeIdx];
    if (!AabbIntersects(n.bounds, box, 0.0)) return;
    if (n.isLeaf) {
        const std::size_t start = n.left;
        const std::size_t end = start + n.right;
        for (std::size_t i = start; i < end; ++i) {
            if (AabbIntersects(items_[i].bounds, box, 0.0)) {
                out.push_back(items_[i].elementIndex);
            }
        }
        return;
    }
    QueryRecursive(n.left, box, out);
    QueryRecursive(n.right, box, out);
}

std::optional<RayHit> BimSpatialIndex::Raycast(
    const Vec3& origin,
    const Vec3& direction,
    double maxDistance) const {
    if (nodes_.empty()) return std::nullopt;
    const double len = std::sqrt(
        direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (len <= 1e-12) return std::nullopt;

    const Vec3 dir{direction.x / len, direction.y / len, direction.z / len};
    constexpr double kInf = 1e30;
    const Vec3 invDir{
        std::abs(dir.x) > 1e-12 ? (1.0 / dir.x) : (dir.x >= 0.0 ? kInf : -kInf),
        std::abs(dir.y) > 1e-12 ? (1.0 / dir.y) : (dir.y >= 0.0 ? kInf : -kInf),
        std::abs(dir.z) > 1e-12 ? (1.0 / dir.z) : (dir.z >= 0.0 ? kInf : -kInf),
    };

    double closestT = maxDistance;
    std::optional<RayHit> bestHit;
    RayRecursive(0, origin, invDir, closestT, bestHit);
    if (bestHit.has_value()) {
        bestHit->hitPoint = {
            origin.x + dir.x * bestHit->distance,
            origin.y + dir.y * bestHit->distance,
            origin.z + dir.z * bestHit->distance,
        };
    }
    return bestHit;
}

void BimSpatialIndex::RayRecursive(
    std::uint32_t nodeIdx,
    const Vec3& origin,
    const Vec3& invDir,
    double& closestT,
    std::optional<RayHit>& bestHit) const {
    const Node& n = nodes_[nodeIdx];
    double nodeT = 0.0;
    if (!RayIntersectsAabb(origin, invDir, n.bounds, closestT, nodeT)) return;
    if (n.isLeaf) {
        const std::size_t start = n.left;
        const std::size_t end = start + n.right;
        for (std::size_t i = start; i < end; ++i) {
            double hitT = 0.0;
            if (RayIntersectsAabb(origin, invDir, items_[i].bounds, closestT, hitT)) {
                closestT = hitT;
                bestHit = RayHit{items_[i].elementIndex, items_[i].globalId, hitT, {}};
            }
        }
        return;
    }
    RayRecursive(n.left, origin, invDir, closestT, bestHit);
    RayRecursive(n.right, origin, invDir, closestT, bestHit);
}

std::vector<std::pair<std::size_t, std::size_t>> BimSpatialIndex::FindCandidateClashPairs(
    double toleranceM,
    bool skipSpaces) const {
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    if (nodes_.empty()) return pairs;

    for (const auto& item : items_) {
        if (skipSpaces && item.type == IfcElementType::Space) continue;
        const Aabb3 query{
            {item.bounds.min.x - toleranceM, item.bounds.min.y - toleranceM, item.bounds.min.z - toleranceM},
            {item.bounds.max.x + toleranceM, item.bounds.max.y + toleranceM, item.bounds.max.z + toleranceM},
        };
        const auto hits = QueryAabb(query);
        for (std::size_t otherIdx : hits) {
            if (otherIdx <= item.elementIndex) continue;
            pairs.emplace_back(item.elementIndex, otherIdx);
        }
    }
    return pairs;
}

SpatialBenchmarkResult BimSpatialIndex::RunScaleBenchmark(std::size_t elementCount) {
    using Clock = std::chrono::steady_clock;
    SpatialBenchmarkResult res;
    res.elementCount = elementCount;

    std::vector<IfcElement> elements;
    elements.reserve(elementCount);
    const std::size_t side = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::cbrt(static_cast<double>(elementCount)))));
    for (std::size_t i = 0; i < elementCount; ++i) {
        const std::size_t ix = i % side;
        const std::size_t iy = (i / side) % side;
        const std::size_t iz = i / (side * side);
        const double x = static_cast<double>(ix) * 4.0;
        const double y = static_cast<double>(iy) * 4.0;
        const double z = static_cast<double>(iz) * 3.5;

        IfcElement el;
        el.globalId = "EL_" + std::to_string(i);
        el.type = IfcElementType::Column;
        el.bounds = {{x, y, z}, {x + 0.5, y + 0.5, z + 3.2}};
        elements.push_back(std::move(el));
    }

    BimSpatialIndex bvh;
    const auto t0 = Clock::now();
    bvh.Build(elements);
    const auto t1 = Clock::now();
    res.bvhBuildMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    const Aabb3 region{{0.0, 0.0, 0.0}, {20.0, 20.0, 10.0}};
    const auto t2 = Clock::now();
    const auto qHits = bvh.QueryAabb(region);
    (void)qHits;
    const auto t3 = Clock::now();
    res.aabbQueryMs = std::chrono::duration<double, std::milli>(t3 - t2).count();

    const auto t4 = Clock::now();
    for (int r = 0; r < 1000; ++r) {
        const double ox = static_cast<double>(r % 40) * 1.5;
        const auto hit = bvh.Raycast({ox, -5.0, 1.5}, {0.1, 1.0, 0.05}, 500.0);
        (void)hit;
    }
    const auto t5 = Clock::now();
    res.raycast1000Ms = std::chrono::duration<double, std::milli>(t5 - t4).count();

    const auto t6 = Clock::now();
    const auto pairs = bvh.FindCandidateClashPairs(0.05, true);
    const auto t7 = Clock::now();
    res.broadphaseClashMs = std::chrono::duration<double, std::milli>(t7 - t6).count();
    res.broadphasePairCount = pairs.size();
    return res;
}

} // namespace spark3d::bim
