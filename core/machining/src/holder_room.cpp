#include "holder_room.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::machining {

namespace {

constexpr double kSpare = 0.05; // Between the holder and the block
constexpr float kUnknown = std::numeric_limits<float>::infinity();

} // namespace

HolderRoom::HolderRoom(const Stock& block, const Tool& tool)
    : left_(block.grid.left), front_(block.grid.front), radius_(tool.holder / 2.0), reach_(tool.reach - kSpare) {
    const auto& grid = block.grid;
    const double width = grid.columns * grid.stepX;
    const double depth = grid.rows * grid.stepY;
    tile_ = std::max({std::max(width, depth) / 300.0, radius_ / 15.0, 0.2});
    columns_ = static_cast<int>(width / tile_) + 1;
    rows_ = static_cast<int>(depth / tile_) + 1;
    around_ = static_cast<int>(radius_ / tile_) + 3;
    tops_.assign(static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows_), kNoHeight);
    float highest = kNoHeight;
    for (int row = 0; row < grid.rows; ++row) {
        const int tileRow = std::min(static_cast<int>((grid.Y(row) - front_) / tile_), rows_ - 1);
        for (int column = 0; column < grid.columns; ++column) {
            const auto at = grid.At(column, row);
            if (block.top[at] > block.bottom[at]) {
                const int tileColumn = std::min(static_cast<int>((grid.X(column) - left_) / tile_), columns_ - 1);
                auto& top = tops_[static_cast<std::size_t>(tileRow * columns_ + tileColumn)];
                top = std::max(top, block.top[at]);
                highest = std::max(highest, top);
            }
        }
    }
    highest_ = static_cast<double>(highest) - reach_;
    tips_.assign(static_cast<std::size_t>(columns_ + 2 * around_) * static_cast<std::size_t>(rows_ + 2 * around_), kUnknown);
}

/// The highest material under the holder, and two tiles around it
double HolderRoom::Highest(double x, double y) const {
    const double reach = radius_ + 2.0 * tile_;
    float top = kNoHeight;
    const auto place = [&](double value, int count) { return static_cast<int>(std::clamp(std::floor(value / tile_), 0.0, count - 1.0)); };
    for (int row = place(y - reach - front_, rows_); row <= place(y + reach - front_, rows_); ++row) {
        for (int column = place(x - reach - left_, columns_); column <= place(x + reach - left_, columns_); ++column) {
            const double toX = std::max(std::abs(left_ + (column + 0.5) * tile_ - x) - 0.5 * tile_, 0.0);
            const double toY = std::max(std::abs(front_ + (row + 0.5) * tile_ - y) - 0.5 * tile_, 0.0);
            if (toX * toX + toY * toY <= reach * reach) {
                top = std::max(top, tops_[static_cast<std::size_t>(row * columns_ + column)]);
            }
        }
    }
    return static_cast<double>(top);
}

double HolderRoom::TipAt(double x, double y) {
    const int width = columns_ + 2 * around_;
    const int column = static_cast<int>(std::floor((x - left_) / tile_)) + around_;
    const int row = static_cast<int>(std::floor((y - front_) / tile_)) + around_;
    if (column < 0 || row < 0 || column >= width || row >= rows_ + 2 * around_) {
        return static_cast<double>(kNoHeight);
    }
    auto& tip = tips_[static_cast<std::size_t>(row * width + column)];
    if (tip == kUnknown) {
        // From the middle of the tile, no place in it is farther away than 0.71 tiles
        tip = static_cast<float>(Highest(left_ + (column - around_ + 0.5) * tile_, front_ + (row - around_ + 0.5) * tile_) - reach_);
    }
    return static_cast<double>(tip);
}

} // namespace spark3d::machining
