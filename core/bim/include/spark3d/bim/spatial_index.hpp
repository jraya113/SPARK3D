#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::bim {

struct RayHit {
    std::size_t elementIndex = 0;
    std::string globalId;
    double distance = 0.0;
    Vec3 hitPoint{};
};

struct SpatialBenchmarkResult {
    std::size_t elementCount = 0;
    double bvhBuildMs = 0.0;
    double aabbQueryMs = 0.0;
    double raycast1000Ms = 0.0;
    double broadphaseClashMs = 0.0;
    std::size_t broadphasePairCount = 0;
};

/// Pure C++20 binary Bounding Volume Hierarchy (BVH) spatial index over `IfcElement` AABBs.
/// Accelerates region queries, ray-picking, and clash broadphase from O(N^2) to O(N log N).
class BimSpatialIndex {
public:
    static constexpr std::size_t kLeafCapacity = 8;

    void Clear();
    void Build(const std::vector<IfcElement>& elements);
    void Build(const IfcDocument& doc) { Build(doc.Elements()); }

    [[nodiscard]] bool Empty() const noexcept { return nodes_.empty(); }
    [[nodiscard]] std::size_t ElementCount() const noexcept { return items_.size(); }
    [[nodiscard]] std::size_t NodeCount() const noexcept { return nodes_.size(); }

    /// Returns indices into the input element vector whose AABB intersects `queryBox`.
    [[nodiscard]] std::vector<std::size_t> QueryAabb(const Aabb3& queryBox) const;

    /// Returns the closest ray-AABB hit along `origin + t * dir` for `t in [0, maxDistance]`.
    [[nodiscard]] std::optional<RayHit> Raycast(
        const Vec3& origin,
        const Vec3& direction,
        double maxDistance = 1e6) const;

    /// Broadphase clash candidate pairs `(indexA, indexB)` with `indexA < indexB`.
    /// Skips Space elements and optional same-host pairs.
    [[nodiscard]] std::vector<std::pair<std::size_t, std::size_t>> FindCandidateClashPairs(
        double toleranceM = 0.0,
        bool skipSpaces = true) const;

    /// Synthesizes a multi-story grid of `elementCount` elements and benchmarks BVH performance.
    [[nodiscard]] static SpatialBenchmarkResult RunScaleBenchmark(std::size_t elementCount = 50000);

private:
    struct Item {
        std::size_t elementIndex = 0;
        std::string globalId;
        IfcElementType type = IfcElementType::Generic;
        Aabb3 bounds{};
        Vec3 center{};
    };

    struct Node {
        Aabb3 bounds{};
        std::uint32_t left = 0;   // Internal: left child; Leaf: start index in items_
        std::uint32_t right = 0;  // Internal: right child; Leaf: item count
        bool isLeaf = false;
    };

    std::uint32_t BuildRecursive(std::size_t begin, std::size_t end);
    void QueryRecursive(std::uint32_t nodeIdx, const Aabb3& box, std::vector<std::size_t>& out) const;
    void RayRecursive(
        std::uint32_t nodeIdx,
        const Vec3& origin,
        const Vec3& invDir,
        double& closestT,
        std::optional<RayHit>& bestHit) const;

    std::vector<Item> items_;
    std::vector<Node> nodes_;
};

} // namespace spark3d::bim
