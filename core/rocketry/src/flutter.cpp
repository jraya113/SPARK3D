#include "spark3d/rocketry/flutter.hpp"

#include "spark3d/rocketry/atmosphere.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::rocketry {

namespace {

/// Area between the outline and the root.
double AreaOf(const std::vector<FinPoint>& outline) {
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const FinPoint& a = outline[i];
        const FinPoint& b = outline[(i + 1) % outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return 0.5 * std::abs(twice);
}

FinCheck Check(const FinSet& fins, double airDensity, double highestPressure) {
    FinCheck check{fins.name, {}, 0.0, highestPressure};
    if (const auto pressure = FlutterPressure(fins)) {
        check.flutterSpeed = std::sqrt(2.0 * *pressure / airDensity);
        check.share = std::sqrt(highestPressure / *pressure);
    }
    return check;
}

/// `highest` gives the highest dynamic pressure for fins on a stage, or on a side group from 0.
template <typename OnStage, typename OnSide>
std::vector<FinCheck> CheckAll(const RocketDesign& design, const LaunchConditions& conditions, OnStage&& onStage, OnSide&& onSide) {
    const double air = StandardAir(conditions.siteHeight, conditions.temperature, conditions.pressure).density;
    std::vector<FinCheck> checks;
    for (const FinSet& fins : design.fins) {
        checks.push_back(Check(fins, air, onStage(fins.stage)));
    }
    for (std::size_t i = 0; i < design.sides.size(); ++i) {
        for (const FinSet& fins : design.sides[i].design.fins) {
            checks.push_back(Check(fins, air, onSide(static_cast<int>(i))));
        }
    }
    return checks;
}

} // namespace

std::optional<double> FlutterPressure(const FinSet& fins) {
    const double root = fins.RootChord();
    const double span = fins.Span();
    const double area = AreaOf(fins.outline);
    if (fins.shearModulus <= 0.0 || root <= 0.0 || span <= 0.0 || area <= 0.0 || fins.thickness <= 0.0) {
        return std::nullopt;
    }
    // Of one fin, as the report counts it.
    const double aspect = span * span / area;
    // Tip chord over root chord of the trapezoid with the same root, height and area.
    const double taper = std::max(0.0, 2.0 * area / (span * root) - 1.0);
    const double thin = fins.thickness / root;
    // The report takes the modulus of a section that twists like 6 J G / (c t^3). J is c t^3 / 3
    // for a flat plate, and close to c t^3 / 6 for a solid airfoil.
    const double effective = fins.shearModulus * (fins.crossSection == FinCrossSection::Airfoil ? 1.0 : 2.0);
    // Equation 18 is (V/a)^2 = G / (24 e k p0 / pi * A^3 / ((t/c)^3 (A + 2)) * (taper + 1) / 2 * p / p0)
    // with e = 0.25 and k = 1.4, which makes its 39.3 psi. The dynamic pressure is k p (V/a)^2 / 2,
    // so the pressure of the air cancels out.
    return std::numbers::pi * effective * thin * thin * thin * (aspect + 2.0) / (6.0 * aspect * aspect * aspect * (taper + 1.0));
}

double FinSideForce(const FinSet& fins, double bodyRadius, double pressure, double mach, double angle) {
    const double span = fins.Span();
    const double area = AreaOf(fins.outline);
    if (span <= 0.0 || area <= 0.0) {
        return 0.0;
    }
    // The formula has no value at the speed of sound, so it stops a little beside it.
    const double beta = std::max(0.5, std::sqrt(std::abs(1.0 - mach * mach)));
    const double wide = beta * span * span / area;
    const double slope = 2.0 * std::numbers::pi * span * span / (1.0 + std::sqrt(1.0 + wide * wide));
    const double body = 1.0 + bodyRadius / (span + bodyRadius); // The body presses more air against the fin.
    return pressure * slope * body * angle;
}

std::vector<FinCheck> CheckFins(const RocketDesign& design, const LaunchConditions& conditions) {
    const auto none = [](int) { return 0.0; };
    return CheckAll(design, conditions, none, none);
}

std::vector<FinCheck> CheckFins(const RocketDesign& design,
                                const MotorPlan& motors,
                                const VerticalFlight& flight,
                                const LaunchConditions& conditions) {
    const StagedRocket rocket(design, motors);
    const auto highest = [&](auto&& isThere) {
        double pressure = 0.0;
        for (std::size_t i = 0; i < std::min(flight.highestPressures.size(), rocket.Phases().size()); ++i) {
            if (isThere(rocket.Phases()[i])) {
                pressure = std::max(pressure, flight.highestPressures[i]);
            }
        }
        return pressure;
    };
    return CheckAll(
        design, conditions,
        [&](int stage) { return highest([&](const StagedRocket::Phase& phase) { return phase.lastStage >= stage; }); },
        [&](int side) { return highest([&](const StagedRocket::Phase& phase) { return rocket.HasSide(side, phase.start); }); });
}

} // namespace spark3d::rocketry
