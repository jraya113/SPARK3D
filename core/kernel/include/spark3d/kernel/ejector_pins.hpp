#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <vector>

namespace spark3d::kernel {

/// Sizes of ejector pins with a cylindrical head, as in ISO 6751, in mm.
struct EjectorSize {
    double diameter;
    double headDiameter;
    double headHeight;
};
/// Saved documents hold the diameter, not the place in the list.
inline constexpr std::array kEjectorSizes{
    EjectorSize{2.0, 4.0, 2.0}, EjectorSize{2.5, 5.0, 2.0}, EjectorSize{3.0, 6.0, 3.0}, EjectorSize{4.0, 8.0, 3.0},
    EjectorSize{5.0, 10.0, 3.0}, EjectorSize{6.0, 12.0, 5.0}, EjectorSize{8.0, 14.0, 5.0}, EjectorSize{10.0, 16.0, 5.0},
    EjectorSize{12.0, 18.0, 7.0}, EjectorSize{16.0, 22.0, 7.0}, EjectorSize{20.0, 26.0, 8.0}, EjectorSize{25.0, 32.0, 10.0}};

/// Pins that push the part off the core. They run through it along `pull` and end flush with its surface.
struct EjectorSpec {
    Vec3 pull{0.0, 0.0, 1.0}; // From the core to the cavity, along an axis of the model
    double diameter = 4.0;
    double behind = 40.0;    // How far the pins stand out behind the core, head included
    double guide = 15.0;     // From the surface down the hole fits closely. Below that it is wider
    double clearance = 0.5;  // How much wider, in diameter
    std::vector<Vec3> places; // Only where they are across `pull` counts
};

struct EjectorPins {
    std::vector<HoleSpec> holes; // In the core
    std::vector<Shape> pins;     // Each as long as `lengths` says
    std::vector<double> lengths;
};

inline constexpr int kMostEjectors = 100;

/// `count` places for pins, as far apart from each other as they can be, where the two halves leave room
/// for the part, its surface is level, and the core has no hole. Several parts of the same size share the
/// pins evenly, in the same places on each.
[[nodiscard]] Result<std::vector<Vec3>> FindEjectorPlaces(const Shape& core, const Shape& cavity, const EjectorSpec& spec, int count);

[[nodiscard]] Result<EjectorPins> MakeEjectorPins(const Shape& core, const EjectorSpec& spec);

} // namespace spark3d::kernel
