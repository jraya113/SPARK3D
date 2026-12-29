#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>

namespace spark3d::simulation {

/// A place on the surface of a body where the user reads the results.
struct Probe {
    int id = 0;
    std::string name;
    std::string bodyId;
    kernel::Vec3 at; // On the body before it moves

    friend bool operator==(const Probe& a, const Probe& b) {
        return a.id == b.id && a.name == b.name && a.bodyId == b.bodyId && a.at.x == b.at.x && a.at.y == b.at.y && a.at.z == b.at.z;
    }
};

} // namespace spark3d::simulation
