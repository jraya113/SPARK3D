#pragma once

#include "spark3d/aircraft/electric_drive.hpp"
#include "spark3d/hobby/hobby_parts.hpp"

namespace spark3d::aircraft {

// Drives from the tables of parts that people buy.

/// A single cell to build a pack from, and not a pack with a plug.
[[nodiscard]] bool IsBareCell(const hobby::Battery& battery);

/// Bare cells become a pack of `cells` in series. The voltage and the usable part are those of the type, and so is
/// the resistance when the maker does not publish it.
[[nodiscard]] Battery BatteryFrom(const hobby::Battery& battery, int cells);
/// Of that battery, in kg. 0 when it is not published.
[[nodiscard]] double WeightFrom(const hobby::Battery& battery, int cells);

/// What the maker does not publish stays as it is in `before`.
[[nodiscard]] Motor MotorFrom(const hobby::Motor& motor, const Motor& before);

} // namespace spark3d::aircraft
