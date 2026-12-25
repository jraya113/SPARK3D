#pragma once

#include <vector>

namespace spark3d::recognition {

/// A number without the rounding errors that files bring along.
[[nodiscard]] double Clean(double value);

/// How sizes that were measured become the ones that the designer probably
/// meant.
struct SizeRule {
  double slack =
      0.0; // How far something may move for it, in mm. 0 only cleans numbers
  std::vector<double> steps{}; // Round numbers, the coarsest first

  /// A size never becomes 0, but a place may.
  [[nodiscard]] double Round(double value, bool isPlace = false) const;
};

} // namespace spark3d::recognition
