#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::assembly {

/// A piece of a line, by its distance from the start of the line in mm.
struct Span {
    double from = 0.0;
    double to = 0.0;
};

/// Where lines run through the material of a solid.
///
/// `starts` are the starts of lines that all go in the direction of `along`. The answer has one
/// entry for each of them, with its spans in order. Only the first `length` mm of a line count.
/// Fails for a shape without a solid.
[[nodiscard]] kernel::Result<std::vector<std::vector<Span>>> MaterialAlong(const kernel::Shape& shape,
                                                                           const std::vector<kernel::Vec3>& starts,
                                                                           const kernel::Vec3& along, double length);

} // namespace spark3d::assembly
