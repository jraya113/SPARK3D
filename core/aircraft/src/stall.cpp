#include "spark3d/aircraft/stall.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>

namespace spark3d::aircraft {

namespace {

constexpr double kGravity = constants::kStandardGravity;
/// A wing stalls first where it carries most, so as a whole it reaches less than its airfoil.
constexpr double kWholeWing = 0.9;

/// The height of a line of points at `x`. They run in one direction along X.
double HeightAt(const std::vector<kernel::Vec2>& line, double x) {
    for (std::size_t i = 1; i < line.size(); ++i) {
        const auto& a = line[i - 1];
        const auto& b = line[i];
        if ((a.u <= x && x <= b.u) || (b.u <= x && x <= a.u)) {
            return a.u == b.u ? a.v : std::lerp(a.v, b.v, (x - a.u) / (b.u - a.u));
        }
    }
    return 0.0;
}

} // namespace

AirfoilShape ShapeOf(const Airfoil& airfoil) {
    AirfoilShape out;
    const auto& points = airfoil.points;
    if (points.size() < 3) {
        return out;
    }
    const auto front = std::ranges::min_element(points, {}, &kernel::Vec2::u);
    const std::vector<kernel::Vec2> top(points.begin(), std::next(front));
    const std::vector<kernel::Vec2> bottom(front, points.end());
    constexpr int kPlaces = 50;
    for (int i = 1; i < kPlaces; ++i) {
        const double x = static_cast<double>(i) / kPlaces;
        const double above = HeightAt(top, x);
        const double below = HeightAt(bottom, x);
        out.thickness = std::max(out.thickness, above - below);
        out.camber = std::max(out.camber, 0.5 * (above + below));
    }
    return out;
}

double LargestLift(const AirfoilShape& airfoil, double reynolds) {
    // Fitted to what the method of XFOIL gives for NACA airfoils with 0 to 6% camber at 40% of the
    // chord and 6 to 18% thickness, for Reynolds numbers from 50,000 to 1 million.
    const double camber = std::clamp(airfoil.camber, 0.0, 0.06) / 0.02;
    const double thickness = std::clamp(airfoil.thickness, 0.06, 0.18) / 0.12 - 1.0;
    const double faster = std::log10(std::clamp(reynolds, 5.0e4, 1.0e6) / 2.0e5);
    return 1.08 + 0.151 * camber + 0.437 * thickness - 0.502 * thickness * thickness + 0.188 * faster - 0.11 * camber * thickness;
}

kernel::Result<Stall> EstimateStall(const WingSpec& wing, double massKg, double airDensity, double kinematicViscosity) {
    using Out = kernel::Result<Stall>;
    const auto size = MeasureWing(wing);
    if (!size) {
        return Out::Failure(size.error);
    }
    if (!(massKg > 0.0) || !(airDensity > 0.0) || !(kinematicViscosity > 0.0)) {
        return Out::Failure("The stall speed needs a mass and air");
    }
    const auto& stations = wing.stations;
    const auto& inner = stations.front();
    const auto& outer = stations.back();
    const double back = outer.leadingEdgeMm + 0.25 * outer.chordMm - inner.leadingEdgeMm - 0.25 * inner.chordMm;
    const double sweep = std::cos(std::atan(back / (outer.spanMm - inner.spanMm)));
    Stall out;
    out.speedMs = 10.0;
    for (int i = 0; i < 20; ++i) { // The lift depends a little on the speed
        double sum = 0.0;
        double area = 0.0;
        for (std::size_t s = 1; s < stations.size(); ++s) {
            for (const auto* station : {&stations[s - 1], &stations[s]}) {
                const double part = station->chordMm * (stations[s].spanMm - stations[s - 1].spanMm);
                const double reynolds = out.speedMs * station->chordMm * 1.0e-3 / kinematicViscosity;
                sum += part * LargestLift(ShapeOf(station->airfoil), reynolds);
                area += part;
            }
        }
        out.liftCoefficient = kWholeWing * sweep * sum / area;
        out.speedMs =
            std::sqrt(2.0 * massKg * kGravity / (airDensity * size.value.areaMm2 * 1.0e-6 * out.liftCoefficient));
    }
    return Out::Success(out);
}

} // namespace spark3d::aircraft
