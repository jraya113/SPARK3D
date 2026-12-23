#pragma once

#include "spark3d/kernel/mesh_shape.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <vector>

namespace spark3d::meshedit {

/// Answers how far points are from a mesh and whether they are inside, quickly for many points.
class DistanceField {
public:
    explicit DistanceField(const kernel::Triangles& mesh);

    struct Nearest {
        kernel::Vec3 point{};
        std::size_t triangle = 0;
        double distance = 0.0;
    };
    /// Faster when it is known to lie closer than `within`.
    [[nodiscard]] Nearest NearestTo(const kernel::Vec3& p, double within = std::numeric_limits<double>::max()) const;

    /// How often the surface goes around the point: about 1 inside and 0 outside, also when the mesh has
    /// openings.
    [[nodiscard]] double Winding(const kernel::Vec3& p) const;

    /// The distance from the surface, positive inside.
    [[nodiscard]] double Depth(const kernel::Vec3& p) const;

    [[nodiscard]] const kernel::Vec3& Low() const { return low_; }
    [[nodiscard]] const kernel::Vec3& High() const { return high_; }

private:
    struct Node {
        kernel::Vec3 low{}, high{};
        kernel::Vec3 center{}; // Weighted by area
        kernel::Vec3 dipole{}; // Sum of the area vectors
        double reach = 0.0;    // From the center to the farthest corner
        int first = 0, count = 0; // Triangles of a leaf, in order_
        int left = -1, right = -1;
    };
    int Build(int first, int count);

    std::vector<std::array<kernel::Vec3, 3>> triangles_;
    std::vector<kernel::Vec3> centers_;
    std::vector<int> order_;
    std::vector<Node> nodes_;
    kernel::Vec3 low_{}, high_{};
};

} // namespace spark3d::meshedit
