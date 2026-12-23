#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <span>
#include <string>

namespace spark3d::generators {

/// The numbers are stored in saved documents, so append and never reorder.
enum class SplineKind { Parallel,   // Straight sides, ISO 14
                        Involute }; // Like a gear with short teeth, 30 degrees, ISO 4156

/// Straight-sided splines, light series first and then the medium one. A saved document holds a place in this
/// list, so append.
struct ParallelSpline {
    int count = 0;
    double inner = 0.0; // Diameter
    double outer = 0.0;
    double width = 0.0; // Of a tooth of the shaft

    /// "6 x 23 x 26"
    [[nodiscard]] std::string Name() const;
};
[[nodiscard]] std::span<const ParallelSpline> ParallelSplines();
/// The one whose outer (of a shaft) or inner diameter comes closest.
[[nodiscard]] int NearestSpline(double diameter, bool shaft);

struct SplineSpec {
    SplineKind kind = SplineKind::Parallel;
    int size = 0;          // In ParallelSplines
    double module = 2.0;   // Of involute splines
    int teeth = 12;
    double play = 0.05;    // How much wider the gaps of the hub are than the teeth of the shaft
};

struct SplineFacts {
    double shaftOuter = 0.0; // Diameters
    double shaftInner = 0.0;
    double hubOuter = 0.0;
    double hubInner = 0.0;
    int teeth = 0;
    double contact = 0.0; // Height at which the teeth touch
};
[[nodiscard]] kernel::Result<SplineFacts> DescribeSpline(const SplineSpec& spec);

/// Everything inside the outline of the splined shaft, around the Z axis from Z = 0 upwards.
[[nodiscard]] kernel::Result<kernel::Shape> MakeSplineShaft(const SplineSpec& spec, double length);
/// What has to be cut out of a hub for it.
[[nodiscard]] kernel::Result<kernel::Shape> MakeSplineHole(const SplineSpec& spec, double length);

} // namespace spark3d::generators
