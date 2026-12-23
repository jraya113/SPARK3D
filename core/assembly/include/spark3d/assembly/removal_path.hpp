#pragma once

#include "spark3d/assembly/contact.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace spark3d::assembly {

/// How to take a part out of an assembly without running into the others.
struct RemovalPath {
    /// Where the origin and the axes of the model go at each corner of the way. It starts where the part is
    /// and ends outside of everything. MotionAt says what happens between two of them.
    std::vector<kernel::Plane3> places;
    std::vector<double> lengths;     // How far the part has come at each corner, in mm. A turn counts too
    std::vector<std::size_t> leftOut; // Obstacles that the part runs into from the start
    kernel::Vec3 center{};           // It turns around this point of its own.

    [[nodiscard]] double Length() const { return lengths.empty() ? 0.0 : lengths.back(); }
    /// `at` counts from 0 to Length().
    [[nodiscard]] kernel::Plane3 MotionAt(double at) const;
};

struct RemovalOptions {
    bool mayTurn = true;
    int mostTries = 3000; // It takes longer with each one.
};

/// The surfaces are where the parts are in the model. `goesOn` is asked with the share of the tries that are
/// used up, and stops the search with false.
[[nodiscard]] kernel::Result<RemovalPath> FindRemovalPath(const std::vector<std::shared_ptr<const ContactSurface>>& moving,
                                                          const std::vector<std::shared_ptr<const ContactSurface>>& obstacles,
                                                          const RemovalOptions& options = {},
                                                          const std::function<bool(double)>& goesOn = {});

} // namespace spark3d::assembly
