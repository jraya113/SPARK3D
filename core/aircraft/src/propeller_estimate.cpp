#include "spark3d/aircraft/propeller_estimate.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::aircraft {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr int kElements = 20; // Along a blade
constexpr int kSteps = 12;    // Advance ratios up to where the thrust ends
constexpr double kHub = 0.18; // Where the blade starts, as a part of the radius

// One usual blade. These six values were fitted to the performance that APC publishes for 26 of its
// propellers of 5 to 11 inches, with two and three blades, at a tip speed of 90 m/s.
constexpr double kWidest = 0.258;      // Chord / radius
constexpr double kZeroLift = 0.108;    // Radians. A cambered blade still lifts at this much less than 0
constexpr double kLiftSlope = 4.0;     // For each radian. Less than for a wing in calm air
constexpr double kMostLift = 1.32;     // Where the air leaves the blade
constexpr double kLeastDrag = 0.010;
constexpr double kDragByLift = 0.047;

double ChordAt(double r) {
    const double outside = std::max(0.0, r - 0.45);
    const double inside = std::max(0.0, 0.35 - r);
    return kWidest * std::max(0.25, 1.0 - 1.1 * outside * std::sqrt(outside) - 1.5 * inside);
}

struct Coefficients {
    double lift = 0.0;
    double drag = 0.0;
};

Coefficients BladeAt(double angle) {
    const double steady = kLiftSlope * (angle + kZeroLift);
    const double past = std::max(0.0, std::abs(steady) - 0.9 * kMostLift);
    Coefficients out;
    out.lift = kMostLift * std::tanh(steady / kMostLift);
    out.drag = kLeastDrag + kDragByLift * out.lift * out.lift + 0.35 * past * past / (1.0 + past);
    return out;
}

/// The flow at one place of the blade, for an angle between the air and the plane of the propeller.
struct Element {
    double radius;  // As a part of the whole one
    double twist;   // Radians
    double filled;  // Part of the circle at this radius that the blades fill
    int blades;
    double advance; // Speed / speed of the tip

    struct Flow {
        double thrust = 0.0; // Force coefficients along the shaft and against the turning
        double torque = 0.0;
        double along = 0.0;  // How much the propeller speeds up the air along the shaft and around it
        double around = 0.0;
    };
    [[nodiscard]] Flow At(double angle) const {
        const double s = std::sin(angle);
        const double c = std::cos(angle);
        const auto blade = BladeAt(twist - angle);
        // Prandtl: air flows around the tips.
        const double loss =
            std::max(1.0e-3, 2.0 / kPi * std::acos(std::exp(-0.5 * blades * (1.0 - radius) / (radius * s))));
        Flow out;
        out.thrust = blade.lift * c - blade.drag * s;
        out.torque = blade.lift * s + blade.drag * c;
        out.along = filled * out.thrust / (4.0 * loss * s * s);
        out.around = filled * out.torque / (4.0 * loss * s * c);
        return out;
    }
    /// Grows with the angle, and is 0 at the one where the blade and the air agree.
    [[nodiscard]] double Mismatch(double angle) const {
        const Flow flow = At(angle);
        return std::sin(angle) * (1.0 - flow.along) - advance / radius * std::cos(angle) * (1.0 + flow.around);
    }
};

PropellerPoint PointAt(double pitchRatio, int blades, double advanceRatio) {
    PropellerPoint out{advanceRatio, 0.0, 0.0};
    constexpr double kWide = (1.0 - kHub) / kElements;
    for (int i = 0; i < kElements; ++i) {
        const double r = kHub + (i + 0.5) * kWide;
        const Element element{r, std::atan(pitchRatio / (kPi * r)), blades * ChordAt(r) / (2.0 * kPi * r), blades,
                              advanceRatio / kPi};
        double low = 1.0e-5;
        double high = 0.5 * kPi - 1.0e-3;
        for (int step = 0; step < 40; ++step) {
            const double middle = 0.5 * (low + high);
            (element.Mismatch(middle) < 0.0 ? low : high) = middle;
        }
        const double angle = 0.5 * (low + high);
        const auto flow = element.At(angle);
        const double speed = r / (1.0 + flow.around) / std::cos(angle); // Of the air, in speeds of the tip
        const double share = 0.25 * std::pow(kPi, 3) * speed * speed * element.filled * r * kWide;
        out.thrustCoefficient += share * flow.thrust;
        out.powerCoefficient += share * flow.torque * r * kPi;
    }
    return out;
}

} // namespace

kernel::Result<Propeller> EstimatePropeller(double diameterMm, double pitchMm, int blades) {
    using Out = kernel::Result<Propeller>;
    if (!(diameterMm > 0.0) || !std::isfinite(diameterMm)) {
        return Out::Failure("The propeller needs a diameter");
    }
    const double ratio = pitchMm / diameterMm;
    if (!(ratio >= 0.2) || !(ratio <= 1.6)) {
        return Out::Failure("The pitch of a propeller is 0.2 to 1.6 times its diameter");
    }
    if (blades < 2 || blades > 8) {
        return Out::Failure("A propeller has 2 to 8 blades");
    }
    // The thrust ends a little above the pitch, because the blades are cambered.
    double low = ratio;
    double high = ratio + 0.8;
    for (int i = 0; i < 30; ++i) {
        const double middle = 0.5 * (low + high);
        (PointAt(ratio, blades, middle).thrustCoefficient > 0.0 ? low : high) = middle;
    }
    Propeller out;
    out.diameterMm = diameterMm;
    out.pitchMm = pitchMm;
    out.blades = blades;
    for (int i = 0; i <= kSteps; ++i) {
        PropellerPoint point = PointAt(ratio, blades, low * i / kSteps);
        point.powerCoefficient = std::max(0.0, point.powerCoefficient);
        out.points.push_back(point);
    }
    return Out::Success(std::move(out));
}

double UsualPitchMm(double diameterMm) { return std::round(10.0 * (diameterMm < 180.0 ? 0.85 : 0.45) * diameterMm) / 10.0; }

int UsualBlades(double diameterMm) { return diameterMm < 180.0 ? 3 : 2; }

} // namespace spark3d::aircraft
