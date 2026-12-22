#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <optional>
#include <vector>

namespace spark3d::assembly {

struct ExplodedPart {
    kernel::BoundingBox box{};
    bool base = false;                // Stays where it is
    std::optional<kernel::Vec3> axis; // The line along which it was put in, if that is known. Any length
};

/// How far to move each part so that all of them can be seen apart: away from the base, in the order in
/// which they lie, with this gap. Without a base, the largest part is one.
[[nodiscard]] std::vector<kernel::Vec3> Explode(const std::vector<ExplodedPart>& parts, double gap);

} // namespace spark3d::assembly
