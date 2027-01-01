#pragma once

#include "spark3d/aircraft/electric_drive.hpp"

namespace spark3d::aircraft {

/// The test values that a usual model propeller of this diameter, pitch and number of blades would
/// have. An estimate by blade elements: most two-blade propellers give up to 15% more or less thrust,
/// and those with three blades differ more, because their blades are wide or slim. Fails for a pitch
/// outside 0.2 to 1.6 times the diameter, or other than 2 to 8 blades.
[[nodiscard]] kernel::Result<Propeller> EstimatePropeller(double diameterMm, double pitchMm, int blades);

/// What is usual for this size. Small ones have three steep blades, larger ones two flat ones.
[[nodiscard]] double UsualPitchMm(double diameterMm);
[[nodiscard]] int UsualBlades(double diameterMm);

} // namespace spark3d::aircraft
