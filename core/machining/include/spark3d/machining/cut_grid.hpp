#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <cstddef>
#include <limits>
#include <vector>

namespace spark3d::machining {

/// Places in rows over the block, seen from the tool. Each one stands for the small field around it.
struct Grid {
    double left = 0.0; // The corner of the block with the smallest x and y
    double front = 0.0;
    double stepX = 1.0;
    double stepY = 1.0;
    int columns = 0;
    int rows = 0;

    [[nodiscard]] double X(int column) const noexcept { return left + (column + 0.5) * stepX; }
    [[nodiscard]] double Y(int row) const noexcept { return front + (row + 0.5) * stepY; }
    [[nodiscard]] std::size_t Count() const noexcept {
        return static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows);
    }
    [[nodiscard]] std::size_t At(int column, int row) const noexcept {
        return static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column);
    }
};

/// Fields of about `step` that fill the block exactly. They get larger when there would be more than `most`.
[[nodiscard]] Grid GridOver(const kernel::BoundingBox& block, double step, std::size_t most = 2'500'000);

/// The height of nothing
inline constexpr float kNoHeight = -std::numeric_limits<float>::infinity();

/// How high the highest triangle is over each place of the grid. kNoHeight where there is none.
[[nodiscard]] std::vector<float> HeightsOver(const kernel::Triangles& mesh, const Grid& grid);

/// The material over each place reaches from `bottom` to `top`. There is none where `top` is not above `bottom`.
struct Stock {
    Grid grid;
    std::vector<float> top;
    std::vector<float> bottom;

    [[nodiscard]] double Volume() const noexcept;
};

[[nodiscard]] Stock FullBlock(const kernel::BoundingBox& block, const Grid& grid);

/// The same material after it was turned over around the X axis: y and z change their signs.
[[nodiscard]] Stock TurnedOver(const Stock& stock);

/// The material as triangles, to show it. Neighbors that differ by more than `edge` get a wall between them.
[[nodiscard]] kernel::Triangles MeshOf(const Stock& stock, double edge);

} // namespace spark3d::machining
