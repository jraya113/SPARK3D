#pragma once

#include "spark3d/machining/cut_grid.hpp"
#include "spark3d/machining/machine.hpp"

#include <vector>

namespace spark3d::machining {

/// How deep a tool can go before its holder meets the block
class HolderRoom {
public:
    HolderRoom() = default;
    /// The block may lose material afterwards, but it must not get any. It has to outlive this.
    HolderRoom(const Stock& block, const Tool& tool);

    /// Whether the holder is free everywhere at this height of the tip
    [[nodiscard]] bool IsFreeAt(double tip) const noexcept { return tip >= highest_; }
    /// The lowest height of the tip here. Good for everything up to Step() away as well.
    [[nodiscard]] double TipAt(double x, double y);
    [[nodiscard]] double Step() const noexcept { return tile_; }

private:
    [[nodiscard]] double Highest(double x, double y) const;

    std::vector<float> tops_; // The highest material in each tile
    std::vector<float> tips_; // For each tile and the ones around the block, found when somebody asks
    double left_ = 0.0;
    double front_ = 0.0;
    double tile_ = 1.0;
    double radius_ = 0.0;
    double reach_ = 0.0;
    double highest_ = static_cast<double>(kNoHeight);
    int columns_ = 0;
    int rows_ = 0;
    int around_ = 0;
};

} // namespace spark3d::machining
