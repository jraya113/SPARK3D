#pragma once

#include <string>
#include <variant>
#include <vector>

namespace spark3d::rocketry {

// All values are in SI units: meters, kilograms, seconds, newtons and radians.
// Positions run from the tip of the nose towards the tail.

enum class NoseShape { Conical, Ogive, Ellipsoid, PowerSeries, ParabolicSeries, HaackSeries };

/// One piece of the outer body: a nose cone, a straight tube, a shoulder or a boattail.
/// The pieces follow each other without gaps, from the nose to the tail.
struct BodySection {
    std::string name;
    double length = 0.0;
    double foreRadius = 0.0;
    double aftRadius = 0.0;
    /// Wall thickness. A value of the radius or more makes a solid piece.
    double wallThickness = 0.0;
    double density = 0.0;
    /// Used where the two radii differ.
    NoseShape shape = NoseShape::Conical;
    /// Ogive: 0 cone to 1 tangent ogive. Power series: the exponent, 0 to 1. Parabolic series:
    /// 0 to 1. Haack series: 0 (von Karman) to 1/3 (least volume drag). Unused by the others.
    double shapeParameter = 1.0;

    /// Outer radius at a distance from the front of the piece.
    [[nodiscard]] double RadiusAt(double x) const;
};

enum class FinCrossSection { Square, Rounded, Airfoil };

/// A corner of a fin: `x` from the front of the root chord to the tail, `y` out from the body.
struct FinPoint {
    double x = 0.0;
    double y = 0.0;
};

/// Equal flat fins spaced evenly around the body.
struct FinSet {
    std::string name;
    int count = 3;
    /// Distance from the nose tip to the front of the root chord.
    double position = 0.0;
    double thickness = 0.0;
    double density = 0.0;
    FinCrossSection crossSection = FinCrossSection::Square;
    /// The outline from the front of the root to its back. Both ends have y = 0.
    std::vector<FinPoint> outline;

    [[nodiscard]] double RootChord() const;
    [[nodiscard]] double Span() const;
};

[[nodiscard]] std::vector<FinPoint> TrapezoidalFin(double rootChord,
                                                   double tipChord,
                                                   double sweepLength,
                                                   double span);
[[nodiscard]] std::vector<FinPoint> EllipticalFin(double rootChord, double span);

/// A tube on the outside that guides the rocket along a launch rod.
struct LaunchLug {
    double position = 0.0;
    double length = 0.0;
    double outerRadius = 0.0;
    double innerRadius = 0.0;
    double density = 0.0;
};

/// Anything inside with a known mass: electronics, a parachute, a ring, a ballast weight.
struct MassItem {
    std::string name;
    double mass = 0.0;
    double position = 0.0; ///< Front end.
    double length = 0.0;
    double radius = 0.0;
    double innerRadius = 0.0; ///< Of a ring or a tube.
};

struct RocketDesign {
    std::string name;
    std::vector<BodySection> body;
    std::vector<FinSet> fins;
    std::vector<LaunchLug> lugs;
    std::vector<MassItem> masses;
    /// Height of the bumps in the surface. 60 micrometers is regular paint.
    double surfaceRoughness = 60e-6;
    /// Where the back end of the motor sits, from the nose tip.
    double motorAftPosition = 0.0;
    double motorMountDiameter = 0.0;

    [[nodiscard]] double BodyLength() const;
    [[nodiscard]] double MaxRadius() const;
    /// Where a body piece starts, from the nose tip.
    [[nodiscard]] double SectionStart(std::size_t index) const;
    /// Outer body radius at a distance from the nose tip, 0 outside the body.
    [[nodiscard]] double RadiusAt(double position) const;
    /// What is wrong with the design, in plain words. Empty when it can be calculated.
    /// The calculations below expect a design without problems.
    [[nodiscard]] std::vector<std::string> Problems() const;
};

} // namespace spark3d::rocketry
