#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::aircraft {

/// Where the motors of a drone sit. X points forward, Y to the left and Z up.
struct MotorPlace {
    kernel::Vec3 at{};
    bool clockwise = false; // Seen from above. Neighbors turn in opposite directions
};

struct MultirotorSpec {
    int motorCount = 4;        // Even, from 4 to 12
    double diagonalMm = 450.0; // From a motor to the one across
    bool motorInFront = false; // One arm points forward ("+") instead of between two ("X")

    double plateDiameterMm = 120.0;
    double plateThicknessMm = 3.0;
    double armWidthMm = 16.0;
    double armThicknessMm = 6.0;
    double motorPadDiameterMm = 28.0;
    double motorHoleCircleMm = 16.0; // Four screws on this circle
    double motorHoleDiameterMm = 3.2;
    double shaftHoleDiameterMm = 6.0; // 0 leaves it out
};

[[nodiscard]] kernel::Result<std::vector<MotorPlace>> PlaceMotors(const MultirotorSpec& spec);

/// The largest propeller that keeps `gapMm` to its neighbors.
[[nodiscard]] kernel::Result<double> LargestPropellerMm(const MultirotorSpec& spec, double gapMm = 10.0);

/// One solid: a round plate with arms below it and drilled motor mounts. The top of the arms is at Z = 0.
[[nodiscard]] kernel::Result<kernel::Shape> MakeMultirotorFrame(const MultirotorSpec& spec);

} // namespace spark3d::aircraft
