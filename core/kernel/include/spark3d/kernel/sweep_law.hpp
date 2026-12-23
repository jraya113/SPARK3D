#pragma once

#include <string>
#include <vector>

namespace spark3d::kernel {

/// What a profile looks like at one place of its path.
struct LawPoint {
    double at = 0.0;    // The part of the length of the path: 0 is its start and 1 its end
    double scale = 1.0; // Compared with the profile, seen from the path
    double twistDegrees = 0.0;

    friend bool operator==(const LawPoint&, const LawPoint&) = default;
};
/// Rows from the start of the path to its end. They hold their values before the first and after the last.
struct SweepLaw {
    std::vector<LawPoint> points;
    bool straight = false; // Even steps from row to row. Otherwise smooth ones, which rest at both ends
};

/// What is wrong with the rows, or nothing.
[[nodiscard]] std::string CheckLaw(const std::vector<LawPoint>& points);
/// The values in between never go past those of the rows around them.
[[nodiscard]] LawPoint LawAt(const SweepLaw& law, double at);

} // namespace spark3d::kernel
