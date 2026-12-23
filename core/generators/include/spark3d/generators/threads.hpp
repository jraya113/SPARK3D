#pragma once

#include <string>
#include <vector>

namespace spark3d::generators {

enum class ThreadSeries { MetricCoarse, MetricFine, Unc, Unf };

/// All sizes are in mm, for inch threads too.
struct ThreadSize {
    std::string name; // "M8 x 1.25", or "1/4-20 UNC"
    double diameter = 0.0;
    double pitch = 0.0;
};
[[nodiscard]] const std::vector<ThreadSize>& ThreadSizes(ThreadSeries series);

/// The standard thread of this size, or null.
[[nodiscard]] const ThreadSize* FindThread(double diameter, double pitch, ThreadSeries* series = nullptr);

/// Hole that is drilled before a 60 degree thread is cut.
[[nodiscard]] inline double TapDrill(double diameter, double pitch) {
    return diameter - pitch;
}

} // namespace spark3d::generators
