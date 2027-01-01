#pragma once

#include "spark3d/aircraft/wing.hpp"
#include "spark3d/constants/physical_constants.hpp"

namespace spark3d::aircraft {

/// The thickness and the height of the middle line of an airfoil, as parts of the chord.
struct AirfoilShape {
    double thickness = 0.0;
    double camber = 0.0;
};
[[nodiscard]] AirfoilShape ShapeOf(const Airfoil& airfoil);

/// The largest lift coefficient of an airfoil in even air, for a Reynolds number of speed, chord and
/// viscosity. An estimate for airfoils like those of NACA with four digits, good to about 0.15.
[[nodiscard]] double LargestLift(const AirfoilShape& airfoil, double reynolds);

struct Stall {
    double speedMs = 0.0;
    double liftCoefficient = 0.0; // Of the whole wing
};

/// The slowest speed at which this wing carries the mass, without flaps and without turning.
[[nodiscard]] kernel::Result<Stall> EstimateStall(const WingSpec& wing, double massKg, double airDensity = constants::kSeaLevelAirDensity,
                                                  double kinematicViscosity = 1.461e-5);

} // namespace spark3d::aircraft
