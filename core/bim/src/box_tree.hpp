#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <optional>
#include <utility>
#include <vector>

namespace spark3d::bim {

/// From where to where a line is in the box, within its length. `way` has the length 1.
[[nodiscard]] std::optional<std::pair<double, double>> Inside(const Aabb3& box, const Vec3& start, const Vec3& way, double length);

/// Finds the boxes that a line meets without looking at all of them.
class BoxTree {
public:
    BoxTree() = default;
    explicit BoxTree(const std::vector<Aabb3>& boxes);

    template <typename Visit>
    void Along(const Vec3& start, const Vec3& way, double length, const Visit& visit) const {
        std::size_t at = 0;
        while (at < nodes_.size()) {
            const auto& node = nodes_[at];
            if (!Inside(node.box, start, way, length)) {
                at = node.next;
                continue;
            }
            for (std::size_t i = node.first; i < node.first + node.count; ++i) {
                visit(order_[i]);
            }
            ++at;
        }
    }

private:
    struct Node { // In the order from the top down, each followed by what it holds
        Aabb3 box{};
        std::size_t first = 0;
        std::size_t count = 0; // 0 when it holds two nodes
        std::size_t next = 0;  // After all that it holds
    };
    void Split(const std::vector<Aabb3>& boxes, std::size_t from, std::size_t to);

    std::vector<std::size_t> order_;
    std::vector<Node> nodes_;
};

} // namespace spark3d::bim
