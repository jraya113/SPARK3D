#pragma once

#include "drop_cutter.hpp"

#include "spark3d/machining/cut_grid.hpp"

#include <functional>
#include <vector>

namespace spark3d::machining {

/// Where a tool can be at a height, and the lines around the part there
class FreeRegion {
public:
    /// Looks at the places in this area. Its rim must be free of the part.
    FreeRegion(const DropCutter& cutter, const kernel::BoundingBox& area, double step);

    /// Closed lines, with the part on the right side of the way. They keep out of the part by themselves.
    [[nodiscard]] std::vector<std::vector<kernel::Vec3>> LinesAt(double height) const;

    /// The stretches of the row from `left` to `right` where the tool can be, as pairs of x
    [[nodiscard]] std::vector<kernel::Vec2> StretchesAt(double height, double y, double left, double right) const;

    /// Whether the tool can go straight from a to b at this height
    [[nodiscard]] bool IsFree(const kernel::Vec3& a, const kernel::Vec3& b) const;

    [[nodiscard]] const Grid& Places() const noexcept { return grid_; }

private:
    /// The last free place on the way from a free one to one that is not
    [[nodiscard]] kernel::Vec3 Rim(kernel::Vec3 free, kernel::Vec3 blocked) const;
    [[nodiscard]] bool IsBlocked(std::size_t at, double height) const { return tips_[at] > height + kFine; }

    static constexpr double kFine = 1.0e-4;
    const DropCutter& cutter_;
    Grid grid_;
    std::vector<double> tips_;
};

} // namespace spark3d::machining
