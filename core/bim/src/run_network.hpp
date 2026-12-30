#pragma once

#include "run_joints.hpp"

#include "spark3d/bim/equipment.hpp"

#include <vector>

namespace spark3d::bim {

/// The runs that one source feeds, as a tree
struct RunTree {
    struct Piece { // Of a run, between two joints
        std::size_t run = 0;
        std::size_t before = 0; // The piece that feeds it, or itself for the first ones
        double length = 0.0;
        double loss = 0.0;                // How often the pressure of its speed is lost in the bend or the branch at its start
        double demand = 0.0;              // Of all devices behind it, l/s, or W for heating
        double largest = 0.0;             // Of a single device
        std::vector<std::size_t> devices; // At its end
    };
    std::size_t source = 0; // A place in the list of parts
    Service service = Service::Air;
    std::vector<Piece> pieces; // Each one after the piece that feeds it
    bool isRing = false;
};
[[nodiscard]] std::vector<RunTree> RunTreesOf(const std::vector<IfcElement>& parts);

} // namespace spark3d::bim
