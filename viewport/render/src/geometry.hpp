#pragma once

#include "ray_tree.hpp"
#include "spark3d/render/scene.hpp"

#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace spark3d::render {

struct Ray {
    Vec3f from;
    Vec3f direction; // Of length 1
};

struct Hit {
    float distance = std::numeric_limits<float>::max();
    float u = 0.0F;
    float v = 0.0F;
    std::uint32_t triangle = 0;
    bool found = false;
};

/// All triangles of a scene, in a tree of boxes that finds the first one on a ray.
class Geometry {
public:
    /// `ownTree` leaves Embree out, so that a test can compare both.
    explicit Geometry(std::vector<std::shared_ptr<const Mesh>> meshes, bool ownTree = false);

    [[nodiscard]] bool UsesEmbree() const { return fast_ != nullptr; }

    [[nodiscard]] bool Shows(const std::vector<Object>& objects) const;

    [[nodiscard]] Hit FirstHit(const Ray& ray, float limit) const;
    [[nodiscard]] bool IsBlocked(const Ray& ray, float limit) const;

    struct Place {
        std::uint32_t mesh = 0;
        int face = 0;
        Vec3f point;
        Vec3f flatNormal;
        Vec3f normal;
    };
    [[nodiscard]] Place PlaceOf(const Ray& ray, const Hit& hit) const;
    [[nodiscard]] const Mesh& MeshAt(std::uint32_t index) const { return *meshes_[index]; }

    struct Box; // With sides along the axes

    [[nodiscard]] Vec3f Center() const { return (low_ + high_) * 0.5F; }
    [[nodiscard]] float Radius() const { return std::max(1.0e-3F, 0.5F * Length(high_ - low_)); }

private:
    struct Node {
        Vec3f low;
        std::uint32_t first = 0; // The first triangle, or the first of two child nodes
        Vec3f high;
        std::uint32_t count = 0; // Triangles. Zero in nodes with children
    };
    struct Triangle {
        Vec3f a;
        Vec3f ab;
        Vec3f ac;
    };
    struct Source {
        std::uint32_t mesh = 0;
        std::uint32_t triangle = 0;
    };
    void Build(bool ownTree);
    void SortIntoNodes(const std::vector<Box>& boxes, const std::vector<Vec3f>& middles, std::vector<std::uint32_t>& order);
    template <bool Any>
    [[nodiscard]] Hit Trace(const Ray& ray, float limit) const;

    std::vector<std::shared_ptr<const Mesh>> meshes_;
    std::unique_ptr<RayTree> fast_; // Instead of the nodes
    std::vector<Node> nodes_;
    std::vector<Triangle> triangles_;
    std::vector<Source> sources_;
    Vec3f low_{};
    Vec3f high_{};
};

/// Bends the normals near sharp edges, so that the edges look rounded and catch the light.
class EdgeRounding {
public:
    EdgeRounding(const Geometry& geometry, const std::vector<Object>& objects, float radius);

    [[nodiscard]] Vec3f Bend(const Geometry::Place& place) const;

private:
    struct Piece {
        const Mesh::SharpEdge* edge = nullptr;
        std::uint32_t mesh = 0;
    };
    [[nodiscard]] std::array<int, 3> CellOf(const Vec3f& point) const;
    [[nodiscard]] static std::uint64_t KeyOf(const std::array<int, 3>& cell);

    float radius_ = 0.0F;
    float cell_ = 1.0F;
    std::unordered_map<std::uint64_t, std::vector<Piece>> cells_;
};

} // namespace spark3d::render
